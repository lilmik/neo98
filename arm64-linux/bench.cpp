// Warm-loop comparison. Each engine runs the same IA-32 code and checks its result.
#include "../src/x86_cpu.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdint>
using namespace X86;
static void ok(unsigned v) { assert(v == CpuError::Ok); }
int main() {
    Cpu *cpu=nullptr;
    auto backend=ProcessCpuBackend();
    ok(CreateCpu(backend,cpu));
    constexpr unsigned code=0x10000, data=0x20000, count=5000000;
    ok(cpu->Map(code,4096,Prot::All));
    ok(cpu->Map(data,65536,Prot::Read|Prot::Write));
    std::array<uint32_t,16384> table;
    for(unsigned i=0;i<table.size();++i) table[i]=i*37+1;
    ok(cpu->Write(data,table.data(),sizeof(table)));
    for(unsigned memory: {0u,1u}) {
        // imul eax,eax,13; add eax,ecx; dec ecx; jnz loop
        const unsigned char alu[]={0x6b,0xc0,13,0x01,0xc8,0x49,0x75,0xf8};
        // mov edx,ecx; and edx,16383; add eax,[esi+edx*4]; dec ecx; jnz loop
        const unsigned char load[]={0x89,0xca,0x81,0xe2,0xff,0x3f,0,0,0x03,0x04,0x96,0x49,0x75,0xf2};
        unsigned n=memory?sizeof(load):sizeof(alu);
        ok(cpu->Write(code,memory?load:alu,n));
        ok(cpu->InvalidateCode(code,4096));
        unsigned expected=0;
        for(unsigned i=count;i;--i) expected=memory?expected+table[i&16383]:expected*13+i;
        std::array<double,7> samples;
        for(int j=-1;j<7;++j) {
            ok(cpu->Set(Reg::Eax,0)); ok(cpu->Set(Reg::Ecx,count)); ok(cpu->Set(Reg::Esi,data));
            auto start=std::chrono::steady_clock::now();
            ok(cpu->Run(code,code+n,0));
            double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            unsigned result; ok(cpu->Get(Reg::Eax,result)); assert(result==expected);
            if(j>=0) samples[j]=ms;
        }
        std::sort(samples.begin(),samples.end());
        printf("%s %s median %.3f ms result %08x\n",backend==CpuBackend::Fex?"fex":"unicorn",memory?"load":"alu",samples[3],expected);
    }
    delete cpu;
}
