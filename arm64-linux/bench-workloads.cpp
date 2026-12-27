// SPDX-License-Identifier: GPL-2.0-or-later
// Paired IA-32 workloads without Windows binaries. The guest results are
// checked against host calculations, including every output pixel.
#include "../src/x86_cpu.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
using namespace X86;
using Clock = std::chrono::steady_clock;
using Processor = std::unique_ptr<Cpu>;
static const char *label;
static constexpr unsigned Code=0x10000, Data=0x200000, Target=0x400000, Stack=0x30000, Gate=0x50000;
static void check(bool valid, const char *why) {
    if (!valid) { fprintf(stderr,"%s failed: %s\n",label,why); std::abort(); }
}
static void ok(unsigned code) { if (code) check(false, CpuErrorText(code)); }
static Processor create() {
    Cpu *cpu=nullptr;
    ok(CreateCpu(ProcessCpuBackend(),cpu));
    check(cpu && cpu->Backend()==ProcessCpuBackend(),"backend");
    return Processor(cpu);
}
template<class F> static void measure(const char *what, unsigned units, F f) {
    std::array<double,9> ms;
    for (int i=-1;i<9;++i) {
        auto start=Clock::now();
        f();
        double time=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        if (i>=0) ms[i]=time;
    }
    std::sort(ms.begin(),ms.end());
    printf("%s %-15s count=%u median_ms=%.4f q1=%.4f q3=%.4f\n",label,what,units,ms[4],ms[2],ms[6]);
    fflush(stdout);
}
static unsigned get(Cpu &cpu,int reg) { unsigned v; ok(cpu.Get(reg,v)); return v; }
static void cold() {
    measure("create_run_free",1,[]{
        auto cpu=create();
        const unsigned char code[]={0xb8,0x34,0x12,0,0,0x40,0x90};
        ok(cpu->Map(Code,4096,Prot::All));
        ok(cpu->Write(Code,code,sizeof code));
        ok(cpu->Run(Code,Code+6));
        check(get(*cpu,Reg::Eax)==0x1235,"first run");
    });
}
static void gates() {
    auto cpu=create();
    ok(cpu->Map(Code,4096,Prot::All));
    ok(cpu->Map(Gate,4096,Prot::All));
    ok(cpu->Map(Stack,4096,Prot::Read|Prot::Write));
    // CALL Gate; DEC ECX; JNZ Code; NOP
    const unsigned char code[]={0xe8,0xfb,0xff,0x03,0x00,0x49,0x75,0xf8,0x90},ret=0xc3;
    ok(cpu->Write(Code,code,sizeof code)); ok(cpu->Write(Gate,&ret,1));
    unsigned calls=0;
    ok(cpu->SetGateHook(Gate,Gate+0xfff,[](Cpu &c,unsigned addr,void *ctx){
        check(addr==Gate,"gate address"); ++*static_cast<unsigned*>(ctx);
        ok(c.Set(Reg::Eax,get(c,Reg::Eax)+3));
    },&calls));
    constexpr unsigned count=100000;
    measure("guest_gate",count,[&] {
        calls=0;
        ok(cpu->Set(Reg::Esp,Stack+4080)); ok(cpu->Set(Reg::Eax,0)); ok(cpu->Set(Reg::Ecx,count));
        ok(cpu->Run(Code,Code+8));
        check(calls==count && get(*cpu,Reg::Eax)==count*3 && get(*cpu,Reg::Esp)==Stack+4080,"gate calls");
    });
}
static void pixels() {
    auto cpu=create();
    constexpr unsigned count=640*480, bytes=count*4;
    std::vector<unsigned> src(count),ref(count),dst(count);
    for (unsigned i=0;i<count;++i) {
        unsigned x=i%640,y=i/640;
        src[i]=(x<<15)^(y<<8)^((x*7+y*13)&255);
        ref[i]=((src[i]^0x00ffffffu)&0x00f8fcf8u)|0xff000000u;
    }
    // MOV EAX,[ESI]; XOR EAX,00ffffff; AND EAX,00f8fcf8; OR EAX,ff000000;
    // MOV [EDI],EAX; ADD ESI,4; ADD EDI,4; DEC ECX; JNZ Code; NOP
    const unsigned char code[]={0x8b,0x06,0x35,0xff,0xff,0xff,0,0x25,0xf8,0xfc,0xf8,0,
       0x0d,0,0,0,0xff,0x89,0x07,0x83,0xc6,4,0x83,0xc7,4,0x49,0x75,0xe4,0x90};
    ok(cpu->Map(Code,4096,Prot::All));ok(cpu->Write(Code,code,sizeof code));
    ok(cpu->Map(Data,bytes,Prot::Read));ok(cpu->Map(Target,bytes,Prot::Read|Prot::Write));
    ok(cpu->Write(Data,src.data(),bytes));
    measure("filter_640x480",count,[&]{
        ok(cpu->Set(Reg::Ecx,count));ok(cpu->Set(Reg::Esi,Data));ok(cpu->Set(Reg::Edi,Target));
        ok(cpu->Run(Code,Code+sizeof code-1));
        check(get(*cpu,Reg::Edi)==Target+bytes,"frame size");
    });
    ok(cpu->Read(Target,dst.data(),bytes));check(dst==ref,"pixel data");
}
static void transitions() {
    auto cpu=create();
    if (!cpu->Runs16Bit()) cpu.reset(CreateDualCpu(cpu.release()));
    ok(cpu->Map(0x1000,0x7000,Prot::All)); ok(cpu->Map(Code,4096,Prot::All));
    const unsigned long long gdt[]={0,0x00cf9a000000ffffull,0x00cf92000000ffffull};
    const unsigned long long ldt[]={0,0x00009a000000ffffull};
    ok(cpu->Write(0x4000,gdt,sizeof gdt));ok(cpu->Write(0x5000,ldt,sizeof ldt));
    const DescriptorTable gd{0x4000,23},ld{0x5000,15,0x18,0x82};
    ok(cpu->SetWide(Reg::Gdtr,&gd));ok(cpu->SetWide(Reg::Ldtr,&ld));ok(cpu->Set(Reg::Cr0,1));
    for (int reg:{Reg::Ds,Reg::Es,Reg::Ss}) ok(cpu->Set(reg,0x10));
    const unsigned char inc16[]={0x66,0x40,0x90},inc32[]={0x40,0x90};
    ok(cpu->Write(0x1000,inc16,sizeof inc16));ok(cpu->Write(Code,inc32,sizeof inc32));
    constexpr unsigned count=1000;
    measure("32_16_32",count,[&] {
        ok(cpu->Set(Reg::Eax,0));
        for(unsigned i=0;i<count;++i) {
            ok(cpu->Set(Reg::Cs,0xc));ok(cpu->Set(Reg::Eip,0x1000));ok(cpu->Run(0x1000,0x1002));
            ok(cpu->Set(Reg::Cs,8));ok(cpu->Set(Reg::Eip,Code));ok(cpu->Run(Code,Code+1));
        }
        check(get(*cpu,Reg::Eax)==2*count,"segment switching");
    });
}
int main() {
    label=ProcessCpuBackend()==CpuBackend::Fex?"fex":"unicorn";
    cold();gates();pixels();transitions();
}
