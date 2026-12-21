#pragma once
#include <intrin.h>
// Bambu Scan 01.00.00.50, recon_forte.dll, four temporary default-flag
// streams used by the blue cross reconstruction pass. Do not change other
// callers, the default stream, or streams with flags / custom priorities.
namespace blue {
struct Slot {void *context, *stream;};
static Slot idle[8]{};
static SRWLOCK lock=SRWLOCK_INIT;
static bool eligible(void *caller,bool creating) {
    static bool enabled=[](){
        wchar_t value[8]{};
        GetEnvironmentVariableW(L"BAMBU_BLUE_STREAMS",value,8);
        return value[0]!=L'0';
    }();
    if(!enabled) return false;
#ifdef BRIDGE_TEST
    if(GetEnvironmentVariableW(L"SCAN_STREAM_TEST",nullptr,0)) return true;
#endif
    auto dll=GetModuleHandleW(L"recon_forte.dll");
    if(!dll) return false;
    auto offset=uintptr_t(caller)-uintptr_t(dll);
    return creating ? (offset==0x294ba || offset==0x296e6 || offset==0x296ef || offset==0x296f8)
                    : (offset==0x2a022 || offset==0x2a02b || offset==0x2a034 || offset==0x2a39a);
}
static void *current() {
    auto module=GetModuleHandleW(L"nvcuda.dll");
    if(!module) return nullptr;
    auto ctx=reinterpret_cast<int(*)(void**)>(GetProcAddress(module,"cuCtxGetCurrent"));
    void *value=nullptr;
    return ctx && !ctx(&value) ? value : nullptr;
}
static void *take(void *context) {
    if(!context) return nullptr;
    void *result=nullptr;
    AcquireSRWLockExclusive(&lock);
    for(auto &s:idle) if(s.context==context && s.stream) {
        result=s.stream;
        s={};
        break;
    }
    ReleaseSRWLockExclusive(&lock);
    return result;
}
static bool park(void *context,void *stream) {
    bool kept=false;
    AcquireSRWLockExclusive(&lock);
    for(auto &s:idle) if(!s.stream) {
        s={context,stream};
        kept=true;
        break;
    }
    ReleaseSRWLockExclusive(&lock);
    return kept;
}
static void timing(const char *op,ULONGLONG since,int status) {
    static std::atomic<unsigned> count(0);
    const auto elapsed=GetTickCount64()-since;
    unsigned n=++count;
    if(n<=20 || elapsed>=150 || status || !(n%512)) {
        char label[96];
        sprintf_s(label,"blue %s #%u rc=%d ms",op,n,status);
        record(label,int(elapsed));
    }
}
}
extern "C" {
__declspec(noinline) int cudaStreamCreate(void **stream){
    static auto create=reinterpret_cast<decltype(&cudaStreamCreate)>(runtime("cudaStreamCreate"));
    if(!stream || !blue::eligible(_ReturnAddress(),true)) return create(stream);
    auto start=GetTickCount64();
    if(auto cached=blue::take(blue::current())) {
        *stream=cached;
        blue::timing("reuse",start,0);
        return 0;
    }
    int rc=create(stream);
    blue::timing("create",start,rc);
    return rc;
}
__declspec(noinline) int cudaStreamDestroy(void *stream){
    static auto destroy=reinterpret_cast<decltype(&cudaStreamDestroy)>(runtime("cudaStreamDestroy"));
    if(!stream || !blue::eligible(_ReturnAddress(),false)) return destroy(stream);
    auto start=GetTickCount64();
    auto ctx=blue::current();
    if(ctx) {
        // Do not let work from a previous frame leak into a new frame.
        static auto sync=reinterpret_cast<int(*)(void*)>(runtime("cudaStreamSynchronize"));
        int rc=sync(stream);
        if(rc) {
            blue::timing("sync error",start,rc);
            destroy(stream);
            return rc;
        }
        if(blue::park(ctx,stream)) {
            blue::timing("park",start,0);
            return 0;
        }
    }
    int rc=destroy(stream);
    blue::timing("destroy",start,rc);
    return rc;
}
int cudaDeviceReset(){
    static auto reset=reinterpret_cast<decltype(&cudaDeviceReset)>(runtime("cudaDeviceReset"));
    auto ctx=blue::current();
    AcquireSRWLockExclusive(&blue::lock);
    for(auto &s:blue::idle) if(!ctx || s.context==ctx) s={};
    ReleaseSRWLockExclusive(&blue::lock);
    return reset();
}
}
