// Local app-s1 only. Set FFmpeg's public H.264 AMF encoder options when
// the bundled SKEncoder opens that codec. Leave all other callers unchanged.
// There are no dependencies on private context fields or frame layouts.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <cwchar>
extern "C" IMAGE_DOS_HEADER __ImageBase;
static HMODULE codecLibrary(){
    static HMODULE h=[]()->HMODULE{
        wchar_t file[MAX_PATH]{};
        DWORD n=GetModuleFileNameW((HMODULE)&__ImageBase,file,MAX_PATH);
        if(!n || n>MAX_PATH-30)return nullptr;
        auto tail=wcsrchr(file,L'\\');
        if(!tail)return nullptr;
        tail[1]=0;
        wcscat_s(file,L"s1_avcodec61.dll");
        return LoadLibraryExW(file,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    }();
    return h;
}
extern "C" int avcodec_open2(void* ctx,const void* codec,void** options){
    using Open=int(*)(void*,const void*,void**);
    using Find=const void*(*)(const char*);
    using Set=int(*)(void**,const char*,const char*,int);
    using Free=void(*)(void**);
    auto h=codecLibrary();
    if(!h)return -22;
    static auto open=(Open)GetProcAddress(h,"avcodec_open2");
    static auto find=(Find)GetProcAddress(h,"avcodec_find_encoder_by_name");
    if(!open)return -22;
    HMODULE caller=nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<const wchar_t*>(_ReturnAddress()),&caller);
    wchar_t raw[3]{};
    if(!caller || caller!=GetModuleHandleW(L"SKEncoderOriginal.dll") || !codec || !find ||
       codec!=find("h264_amf") ||
       (GetEnvironmentVariableW(L"BAMBU_S1_TEST_AMF",raw,3)==1 && raw[0]==L'1'))
        return open(ctx,codec,options);
    auto util=GetModuleHandleW(L"avutil-59.dll");
    auto set=util?(Set)GetProcAddress(util,"av_dict_set"):nullptr;
    auto release=util?(Free)GetProcAddress(util,"av_dict_free"):nullptr;
    if(!set || !release)return open(ctx,codec,options);
    void* tmp=nullptr;
    auto dict=options?options:&tmp;
    // On RX 9060 XT the low-latency presets accepted g=15 but only
    // emitted a single IDR. Webcam kept the source Main profile and
    // generated repeated SPS/PPS/IDR packets in our decode tests.
    set(dict,"usage","webcam",0);
    set(dict,"bf","0",0);
    set(dict,"g","15",0);
    set(dict,"header_spacing","15",0);
    int result=open(ctx,codec,dict);
    if(tmp)release(&tmp);
    return result;
}
