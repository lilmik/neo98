// SPDX-License-Identifier: GPL-2.0-or-later
// Run only on a disposable copy of the installed volume.
#include "../tools/gdi_wide_text_fixture.c"
typedef unsigned long long Ticks;
API U CreateFileA(const char *,U,U,void *,U,U,U);
API U WriteFile(U,const void *,U,U *,void *);
API U ReadFile(U,void *,U,U *,void *);
API U CloseHandle(U);
API U DeleteFileA(const char *);
API U QueryPerformanceCounter(Ticks *);
API U QueryPerformanceFrequency(Ticks *);
API U GetACP(void);
API U GetFullPathNameA(const char *,U,char *,char **);
API U GetShortPathNameA(const char *,char *,U);
API U GetLongPathNameA(const char *,char *,U);
API U OemToCharBuffA(const char *,char *,U);
API U CharToOemBuffA(const char *,char *,U);
API int DrawTextA(U,const char *,int,struct Rect *,U);
API U CreateFontIndirectA(const void *);
API U GetTextMetricsA(U,void *);
API U GetCharWidthW(U,U,U,int *);
API U GetKeyboardLayout(U);
API U CreateThread(const U *,U,U (__stdcall *)(U),U,U,U *);
API U WaitForSingleObject(U,U);
API U GetExitCodeThread(U,U *);
API U ResumeThread(U);

static U __stdcall worker(U expected)
{
    return GetKeyboardLayout(0)==expected ? 98 : 1;
}

static void worker_attributes(void)
{
    /* The default WordPad converter uses a suspended thread and a
       SECURITY_ATTRIBUTES record. Its input language matters to RichEdit. */
    U layout=GetKeyboardLayout(0), id=0, result=0, attributes[3]={8,0,1};
    check(layout==0x08040804,57);
    check(!CreateThread(attributes,0,worker,layout,4,&id) && GetLastError()==87,58);
    attributes[0]=12;
    U h=CreateThread(attributes,0,worker,layout,4,&id);
    check(h && id && WaitForSingleObject(h,0)==258,59);
    check(ResumeThread(h)==1 && WaitForSingleObject(h,5000)==0,60);
    check(GetExitCodeThread(h,&result) && result==98 && CloseHandle(h),61);
}

/* The second byte of 0x815c and 0x817c is part of the character. */
static void filenames(void)
{
    static const char name[]="C:\\\x81\x5c\x81\x7c.TMP";
    static const char raw[]="\x1a\x01\x81\x5c\x81\x7c\0\x13";
    char ansi[260], oem[260], *part=0;
    check(CharToOemBuffA(raw,oem,sizeof raw) && OemToCharBuffA(oem,oem,sizeof raw),33);
    for (U i=0; i<sizeof raw; ++i) check(oem[i]==raw[i],34);
    check(GetFullPathNameA("C:\\A\x81\x5c" "b\\..\\\x81\x5c\x81\x7c.TMP",260,ansi,&part)==sizeof name-1,35);
    check(part==ansi+3,36);
    for (U i=0; i<sizeof name; ++i) check(ansi[i]==name[i],37);
    U handle=CreateFileA(name,0x40000000,0,0,1,0x80,0);
    check(handle!=~0u && CloseHandle(handle),38);
    check(GetShortPathNameA(name,oem,260) && GetLongPathNameA(oem,ansi,260)==sizeof name-1,39);
    for (U i=0; i<sizeof name; ++i) check(ansi[i]==name[i],40);
    check(DeleteFileA(name),41);
}

/* WordPad measures individual glyphs even when the current font is Arial. */
static void advances(U dc, U failure)
{
    const W run[] = {0x4e2d,0x4e2d,0x4e2d,0x4e2d};
    int cells[] = {0,0,0,-1};
    struct Point size;
    check(GetCharWidthW(dc,0x4e2c,0x4e2e,cells) && cells[1]>4 && cells[3]==-1,failure);
    check(GetTextExtentPoint32W(dc,run,4,&size) && size.x==4*cells[1],failure+1);
}

static void text(void)
{
    U dc = CreateCompatibleDC(0);
    struct Bitmap b = {40,128,-64,1,32,0,0,0,0,0,0};
    U *bits = 0;
    U bitmap = CreateDIBSection(dc,&b,0,(void **)&bits,0,0);
    check(dc && bitmap && bits, 11);
    U old = SelectObject(dc,bitmap);
    SetTextColor(dc,0xffffff);
    SetBkColor(dc,0);
    SetBkMode(dc,1);
    const W unicode[] = {'N',0x4e2d,0x6587,'9','8'};
    const char ansi[] = "N\xd6\xd0\xce\xc4" "98";
    struct Point a,w;
    check(GetTextExtentPoint32A(dc,ansi,7,&a) && GetTextExtentPoint32W(dc,unicode,5,&w),12);
    check(a.x == w.x && a.y == w.y && a.x >= a.y * 2 && a.y > 0,13);
    clear(bits);
    check(TextOutA(dc,3,4,ansi,7),14);
    save(bits);
    clear(bits);
    check(TextOutW(dc,3,4,unicode,5),15);
    compare(bits,16);
    int da[] = {12,17,0,19,0,11,9}, dw[] = {12,17,19,11,9};
    struct Rect clip = {4,5,65,26};
    clear(bits);
    check(ExtTextOutA(dc,3,4,4,&clip,ansi,7,da),17);
    save(bits);
    clear(bits);
    check(ExtTextOutW(dc,3,4,4,&clip,unicode,5,dw),18);
    compare(bits,19);
    /* Check both the message box's measurement flags and the drawn lines.
       The third character has a backslash as its trail byte. */
    struct { int height,width,angle,orientation,weight; unsigned char props[8]; char face[32]; }
        lf={-14,0,0,0,400,{0,0,0,134,0,0,0,0},"\xcb\xce\xcc\xe5"};
    unsigned char metrics[64];
    U font=CreateFontIndirectA(&lf), previous=SelectObject(dc,font);
    check(font && previous && GetTextMetricsA(dc,metrics) && metrics[52]==134,42);
    const char full[]="\xd6\xd0\xce\xc4\x81\x5c";
    check(GetTextExtentPoint32A(dc,full,2,&a) && a.x>4 && a.y>4,43);
    advances(dc,51);
    struct Rect multi={0,0,a.x+a.x/2,64};
    int lines=DrawTextA(dc,full,-1,&multi,0x2e50);
    check(lines>=a.y*3 && multi.b==lines && multi.r==a.x,44);
    struct Rect single={0,0,a.x+a.x/2,64};
    check(DrawTextA(dc,full,6,&single,0x80c10)==a.y && single.r==3*a.x,45);
    multi.r=a.x+a.x/2;
    clear(bits);
    check(DrawTextA(dc,full,-1,&multi,0x2a50)==lines,46);
    for (int i=0; i<3; ++i) {
        U ink=0;
        for (int y=i*(lines/3); y<(i+1)*(lines/3) && y<64; ++y)
            for (int x=0; x<a.x && x<128; ++x) ink|=bits[y*128+x];
        check(ink!=0,47+i);
    }
    check(SelectObject(dc,previous)==font && DeleteObject(font),50);
    lf.height=-13;
    lf.props[3]=0;
    lf.face[0]='A'; lf.face[1]='r'; lf.face[2]='i'; lf.face[3]='a'; lf.face[4]='l'; lf.face[5]=0;
    font=CreateFontIndirectA(&lf);
    check(font && SelectObject(dc,font)==previous,53);
    advances(dc,54);
    check(SelectObject(dc,previous)==font && DeleteObject(font),56);
    check(SelectObject(dc,old) == bitmap && DeleteObject(bitmap) && DeleteDC(dc),20);
}

static U pattern[16384], copy[16384];
static Ticks results[10];
static void transfer(U chunk, Ticks *clock)
{
    // CP936 filename. Require CREATE_NEW so an existing file is never replaced.
    const char *name = "C:\\\xd6\xd0\xce\xc4" "98.TMP";
    U done = 0, total = 16*1024*1024;
    U h = CreateFileA(name,0x40000000,0,0,1,0x80,0);
    check(h != ~0u,21);
    check(QueryPerformanceCounter(clock),22);
    for (U i=0; i<total; i+=chunk)
    {
        pattern[0] = i;
        check(WriteFile(h,pattern,chunk,&done,0) && done==chunk,23);
    }
    check(CloseHandle(h),24);
    check(QueryPerformanceCounter(clock+1),25);
    h = CreateFileA(name,0x80000000,0,0,3,0x80,0);
    check(h != ~0u,26);
    for (U i=0; i<total; i+=chunk)
    {
        check(ReadFile(h,copy,chunk,&done,0) && done==chunk,27);
        check(copy[0]==i && copy[chunk/4-1]==pattern[chunk/4-1],28);
    }
    check(CloseHandle(h) && QueryPerformanceCounter(clock+2),29);
    check(DeleteFileA(name),30);
}
void mainCRTStartup(void)
{
    check(GetACP()==936,10);
    worker_attributes();
    filenames();
    text();
    for (U i=0; i<16384; ++i) pattern[i]=(i+3)*0x1234567u;
    check(QueryPerformanceFrequency(results) && results[0],31);
    transfer(512,results+1);
    transfer(4096,results+4);
    transfer(65536,results+7);
    U h=CreateFileA("C:\\ZHSTEST.BIN",0x40000000,0,0,1,0x80,0), done=0;
    check(h!=~0u && WriteFile(h,results,sizeof results,&done,0) && done==sizeof results && CloseHandle(h),32);
    ExitProcess(0);
}
