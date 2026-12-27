// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Included by the Linux build of FEXCore, after Core.cpp's own headers.
// Each Win32 process has a new CPU and dispatcher, but Explorer starts
// many processes using identical read-only DLL pages. Keep an in-memory
// copy of eligible translations on the host thread that runs the guests.
// Every hit goes through FEX's regular block loader and SMC tracking.
#include <deque>

namespace FEXCore::Context {
class NEO98Session final {
  struct Image {
    uint64_t Page;
    bool Multiblock, Reduced;
    fextl::vector<uint8_t> Guest, Host;
    fextl::vector<uint64_t> Starts;
    fextl::vector<uint32_t> Offsets, Links;

    size_t Bytes() const {
      return sizeof(*this) + Guest.capacity() + Host.capacity() + Starts.capacity() * sizeof(uint64_t) +
             (Offsets.capacity() + Links.capacity()) * sizeof(uint32_t);
    }
  };

  struct Store {
    std::unordered_map<uint32_t, Image> Images;
    std::deque<uint32_t> Order;
    size_t Size = 0, Requested = 0, Hits = 0, Compared = 0, Failed = 0;

    void Remember(uint32_t RIP, Image&& Block) {
      constexpr size_t Limit = 32 * 1024 * 1024;
      const size_t Bytes = Block.Bytes();
      if (Bytes > Limit) return;
      // Preserve only one translation per address, even if an application
      // repeatedly remaps unrelated code into the same address range.
      if (auto it = Images.find(RIP); it != Images.end()) {
        if (Size - it->second.Bytes() + Bytes > Limit) return;
        Size -= it->second.Bytes();
        it->second = std::move(Block);
      } else {
        while (Size + Bytes > Limit || Order.size() >= 32768) {
          auto Old = Images.find(Order.front());
          Size -= Old->second.Bytes();
          Images.erase(Old);
          Order.pop_front();
        }
        Images.emplace(RIP, std::move(Block));
        Order.push_back(RIP);
      }
      Size += Bytes;
    }
    ~Store() {
      if (Requested && getenv("NEO98_FEX_STATS")) {
        fprintf(stderr, "NEO98 REUSE requested=%zu hits=%zu checked=%zu mismatches=%zu entries=%zu bytes=%zu\n",
                Requested, Hits, Compared, Failed, Images.size(), Size);
      }
    }
  };
  static Store& Local() {
    static thread_local Store Cache;
    return Cache;
  }

  ContextImpl& Context;
  const uint64_t RIP, Page;
  const uint8_t* Source = nullptr;
  Image* Expected = nullptr;
  // Only the exit-linker literals refer to this process's dispatcher.
  // Restore them in a temporary copy, never in the shared image.
  void Relocate(const Image& Block, fextl::vector<uint8_t>& Output) const {
    Output = Block.Host;
    uint64_t Linker = Context.Dispatcher->GetExitFunctionLinkerAddress();
    for (auto Offset : Block.Links) memcpy(Output.data() + Offset, &Linker, sizeof(Linker));
  }

public:
  NEO98Session(ContextImpl& Ctx, uint64_t Address) : Context(Ctx), RIP(Address), Page(Address & ~uint64_t(4095)) {}

  bool Find(std::optional<DiskCache::CodeHitData>& Hit) {
    if (!Context.NEO98ReusablePage || RIP >> 32 || Context.Config.Is64BitMode || Context.Config.GDBSymbols() ||
        Context.CodeCache.IsGeneratingCache || Context.DiskCache.IsReadingDiskCache() || Context.DiskCache.IsWritingDiskCache()) {
      return false;
    }
    // Never reuse a gate, callback return, or another block on its page.
    for (unsigned i = 0; i < 2; ++i) {
      if (Context.NEO98HookBegin[i] < Page + 4096 && Context.NEO98HookEnd[i] > Page) return false;
    }
    auto* Bytes = Context.NEO98ReusablePage(Context.NEO98CodePageOpaque, RIP >> 12);
    if (!Bytes) return false;
    Source = Bytes + (RIP - Page);
    auto& Cache = Local();
    ++Cache.Requested;
    auto it = Cache.Images.find(RIP);
    if (it == Cache.Images.end()) return false;
    auto& Block = it->second;
    // Exact equality across the entire decoded span, including every gap.
    if (Block.Multiblock != bool(Context.Config.Multiblock) || Block.Reduced != Context.NEO98X87Reduced() ||
        memcmp(Source, Block.Guest.data(), Block.Guest.size())) return false;
    ++Cache.Hits;
    if (Context.NEO98VerifyReuse) {
      Expected = &Block;
      return false;
    }
    auto& Data = Hit.emplace();
    Relocate(Block, Data.Blob);
    Data.HostCode = Data.Blob;
    Data.GuestPages = {&Block.Page, 1};
    Data.EntryPointRIPs = Block.Starts;
    Data.EntryPointHostOffsets = Block.Offsets;
    return true;
  }

  void Record(const auto& Code, const auto& Info, const auto& Relocations, uint64_t Length) {
    if (!Source) return;
    if (Expected) {
      // Diagnostic mode translates again and compares all generated code and
      // entry points. No reused instruction executes in this mode.
      auto& Cache = Local();
      ++Cache.Compared;
      fextl::vector<uint8_t> Original;
      Relocate(*Expected, Original);
      bool Same = Length == Expected->Guest.size() && Original.size() == Code.Size &&
                  !memcmp(Original.data(), Code.BlockBegin, Code.Size) && Info.CodePages.size() == 1 &&
                  *Info.CodePages.begin() == Page && Code.EntryPoints.size() == Expected->Starts.size();
      for (size_t i = 0; Same && i < Expected->Starts.size(); ++i) {
        auto Entry = Code.EntryPoints.find(Expected->Starts[i]);
        Same = Entry != Code.EntryPoints.end() && Entry->second == Code.BlockBegin + Expected->Offsets[i];
      }
      if (!Same && ++Cache.Failed <= 3)
        fprintf(stderr, "NEO98 REUSE mismatch at %08x\n", static_cast<unsigned>(RIP));
      return;
    }
    if (!Length || Length > 4096 - (RIP - Page) || Info.CodePages.size() != 1 || *Info.CodePages.begin() != Page ||
        !Code.Size || (Code.Size & 15) || Code.EntryPoints.size() != Info.EntryPoints.size()) return;
    for (const auto& Part : Info.Blocks) {
      if (Part.BlockStatus != Frontend::Decoder::DecodedBlockStatus::SUCCESS || Part.ForceFullSMCDetection ||
          Part.Entry < RIP || Part.Entry + Part.Size > RIP + Length) return;
    }
    Image Fresh{};
    Fresh.Page = Page;
    Fresh.Multiblock = Context.Config.Multiblock;
    Fresh.Reduced = Context.NEO98X87Reduced();
    for (const auto& Item : Relocations) {
      using Type = FEXCore::CPU::RelocationTypes;
      switch (Item.Header.Type) {
      case Type::RELOC_GUEST_RIP_LITERAL:
      case Type::RELOC_GUEST_RIP_MOVE:
        break; // Guest virtual addresses are identical.
      case Type::RELOC_NAMED_SYMBOL_LITERAL: {
        if (Item.NamedSymbolLiteral.Symbol != CPU::RelocNamedSymbolLiteral::NamedSymbol::SYMBOL_LITERAL_EXITFUNCTION_LINKER ||
            Item.Header.Offset + sizeof(uint64_t) > Code.Size) return;
        uint64_t Value;
        memcpy(&Value, Code.BlockBegin + Item.Header.Offset, sizeof(Value));
        if (Value != Context.Dispatcher->GetExitFunctionLinkerAddress()) return;
        Fresh.Links.push_back(Item.Header.Offset);
        break;
      }
      default: return;
      }
    }
    for (auto [Start, Host] : Code.EntryPoints) {
      if (Host < Code.BlockBegin || Host >= Code.BlockBegin + Code.Size ||
          Start < RIP || Start >= RIP + Length || !Info.EntryPoints.contains(Start)) return;
      Fresh.Starts.push_back(Start);
      Fresh.Offsets.push_back(Host - Code.BlockBegin);
    }
    Fresh.Guest.assign(Source, Source + Length);
    Fresh.Host.assign(Code.BlockBegin, Code.BlockBegin + Code.Size);
    for (auto Offset : Fresh.Links) memset(Fresh.Host.data() + Offset, 0, sizeof(uint64_t));
    Local().Remember(RIP, std::move(Fresh));
  }
};
} // namespace FEXCore::Context
