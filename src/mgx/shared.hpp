#pragma once
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <cstdarg>
#include <cstring>
#pragma comment(lib, "bcrypt.lib")
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
inline int us(Clock::time_point start) {return int(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count());}
constexpr int CAP=2048*2048*3;
struct Frame {
    int g,w,h,status,tiles,loadUs,runUs,seq;
    int reserved[8];
    float input[CAP], output[CAP];
};
static_assert(offsetof(Frame,input)==64);
inline fs::path localDir(HMODULE m=nullptr) {
    wchar_t p[32768]{};
    if(!GetModuleFileNameW(m,p,32768))throw std::runtime_error("module path");
    return fs::path(p).parent_path();
}
inline void record(const fs::path& folder,const char* fmt,...) noexcept {
    try {
        SYSTEMTIME t;GetLocalTime(&t);char buf[1000];
        int n=sprintf_s(buf,"%04u-%02u-%02u %02u:%02u:%02u.%03u pid=%lu ",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,GetCurrentProcessId());
        va_list ap;va_start(ap,fmt);vsnprintf_s(buf+n,sizeof(buf)-n,_TRUNCATE,fmt,ap);va_end(ap);
        strcat_s(buf,"\r\n");
        HANDLE f=CreateFileW((folder/L"mgx.log").c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(f!=INVALID_HANDLE_VALUE){DWORD z;WriteFile(f,buf,DWORD(strlen(buf)),&z,nullptr);CloseHandle(f);}
    } catch(...) {}
}
inline std::string digest(const void* data,size_t bytes) {
    BCRYPT_ALG_HANDLE alg=nullptr; unsigned char hash[32]{};
    if(!data||bytes>ULONG_MAX||BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0))return {};
    auto rc=BCryptHash(alg,nullptr,0,(PUCHAR)data,ULONG(bytes),hash,32);
    BCryptCloseAlgorithmProvider(alg,0);
    if(rc)return {};
    std::string out;
    for(auto x:hash){constexpr char d[]="0123456789abcdef";out+=d[x>>4];out+=d[x&15];}
    return out;
}
inline bool valid(int g,int w,int h){return (g==1||g==2)&&w>0&&w<=2048&&h>0&&h<=2048;}
