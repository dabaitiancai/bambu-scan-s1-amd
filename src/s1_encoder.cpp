// Local S1 display test for Scan 01.00.00.50 x64. Only the private app-s1
// directory uses this library. Forward all encoding to the original SDK.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <cstdint>
#include <cstdarg>
extern "C" IMAGE_DOS_HEADER __ImageBase;
static wchar_t folder[MAX_PATH]{};
static HMODULE original(){
    static const auto h=[]()->HMODULE {
        DWORD n=GetModuleFileNameW((HMODULE)&__ImageBase,folder,MAX_PATH);
        if(!n || n>=MAX_PATH-50)return nullptr;
        auto tail=wcsrchr(folder,L'\\');
        if(!tail)return nullptr;
        tail[1]=0;
        wchar_t file[MAX_PATH];
        swprintf_s(file,L"%lsSKEncoderOriginal.dll",folder);
        return LoadLibraryExW(file,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    }();
    return h;
}
template<typename T> static T api(const char* name){
    HMODULE h=original();
    return h?reinterpret_cast<T>(GetProcAddress(h,name)):nullptr;
}
static bool enabled(const wchar_t* key){
    wchar_t v[3]{};
    return GetEnvironmentVariableW(key,v,3)==1 && v[0]==L'1';
}
static void note(const char* fmt,...){
    static const bool on=enabled(L"BAMBU_S1_SCREEN_STATS");
    if(!on || !original())return;
    static SRWLOCK lock=SRWLOCK_INIT;
    wchar_t path[MAX_PATH];
    swprintf_s(path,L"%ls..\\tests\\audit\\s1-live\\screen-%lu.log",folder,GetCurrentProcessId());
    AcquireSRWLockExclusive(&lock);
    FILE* f=nullptr;
    if(!_wfopen_s(&f,path,L"a")){
        SYSTEMTIME t;GetLocalTime(&t);
        fprintf(f,"%02u:%02u:%02u.%03u ",t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
        va_list ap;va_start(ap,fmt);vfprintf(f,fmt,ap);va_end(ap);
        fputc('\n',f);fclose(f);
    }
    ReleaseSRWLockExclusive(&lock);
}
extern "C" int SKEncoderCreateBestType(){
    static auto best=api<int(*)()>("SKEncoderCreateBestType");
    int suggested=best?best():-1;
    // Keep AMF by default. OpenH264 is available as a diagnostic comparison.
    int k=(suggested==3 && enabled(L"BAMBU_S1_TEST_SOFTWARE"))?0:suggested;
    note("select preferred=%d selected=%d",suggested,k);
    return k;
}
extern "C" void* SKEncoderCreate(int k){
    static auto make=api<void*(*)(int)>("SKEncoderCreate");
    auto p=make?make(k):nullptr;
    note("create type=%d success=%d",k,p!=nullptr);
    return p;
}
extern "C" int SKEncoderOpen(void* ctx){
    static auto open=api<int(*)(void*)>("SKEncoderOpen");
    int rc=open?open(ctx):-1;
    note("open rc=%d",rc);
    return rc;
}
static std::atomic<unsigned> submitted{},returned{},idrCount{},emptyFrames{};
extern "C" int SKEncoderSendNv12Frame(void* ctx,const unsigned char* data,int w,int h){
    static auto send=api<int(*)(void*,const unsigned char*,int,int)>("SKEncoderSendNv12Frame");
    unsigned i=++submitted;
    using Compose=const unsigned char*(*)(const unsigned char*,int,int);
    auto camera=GetModuleHandleW(L"scanrgb.dll");
    auto compose=camera?reinterpret_cast<Compose>(GetProcAddress(camera,"S1PreviewNV12")):nullptr;
    const auto* display=compose?compose(data,w,h):data;
    static std::atomic<unsigned> composited{};
    if(display!=data)++composited;
    static const bool stats=enabled(L"BAMBU_S1_SCREEN_STATS");
    // Sample the luma plane in memory only. No images or packet payloads are saved.
    int range=-1;
    if(stats && data && w>=64 && h>=36 && w<=8192 && h<=8192){
        int lo=255,hi=0;
        for(int y=h/72;y<h;y+=h/36)for(int x=w/128;x<w;x+=w/64){
            int luma=data[size_t(y)*w+x];
            if(luma<lo)lo=luma;
            if(luma>hi)hi=luma;
        }
        range=hi-lo;
        if(range<5)++emptyFrames;
    }
    int rc=send?send(ctx,display,w,h):-1;
    if(i<=3 || i%30==0 || rc<0)
        note("input n=%u size=%dx%d lumaRange=%d nearFlatTotal=%u camera=%d compositeTotal=%u rc=%d",i,w,h,range,emptyFrames.load(),compose!=nullptr,composited.load(),rc);
    return rc;
}
extern "C" bool SKEncoderGetPacket(void* ctx,unsigned char** data,size_t* len,int* a,int* w,int* h){
    static auto get=api<bool(*)(void*,unsigned char**,size_t*,int*,int*,int*)>("SKEncoderGetPacket");
    if(!get || !get(ctx,data,len,a,w,h))return false;
    unsigned n=++returned;
    bool key=false;
    if(data && *data && len && *len<16777216){
        auto p=*data;
        for(size_t j=3;j<*len;++j)
            if((p[j]&31)==5 && p[j-1]==1 && !p[j-2] && !p[j-3]){key=true;break;}
    }
    if(key)++idrCount;
    if(n<=3 || n%30==0 || key)
        note("output n=%u size=%dx%d bytes=%zu idr=%d idrTotal=%u",n,w?*w:0,h?*h:0,len?*len:0,key,idrCount.load());
    return true;
}
