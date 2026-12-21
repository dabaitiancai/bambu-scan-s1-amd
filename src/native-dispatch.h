#pragma once
#include <cstring>
// Optional hybrid path for Scan 01.00.00.50. Registration stays on the
// existing runtime. No foreign stream, event or surface handles go to HIP.
namespace scanhip {
struct Op {const char* name; int kind,bits;};
static constexpr Op ops[]={
#include "native-table.inc"
};
static constexpr int count=sizeof(ops)/sizeof(ops[0]);
static std::atomic<const void*> hosts[count]{};
static std::atomic<void**> owners[count]{};
static bool enabled(){
    static const bool active=[](){
        wchar_t buf[4]{};
        return GetEnvironmentVariableW(L"BAMBU_NATIVE_OPS",buf,4)==1 && buf[0]==L'1';
    }();
    return active;
}
static void store(void** module,const void* host,const char* name){
    if(!name || !enabled())return;
    for(int i=0;i<count;i++)if(!strcmp(name,ops[i].name)){owners[i]=module;hosts[i]=host;return;}
}
static void release(void** module){
    for(int i=0;i<count;i++)if(owners[i]==module){hosts[i]=nullptr;owners[i]=nullptr;}
}
using Launch=int (*)(int,int,void**,void*);
static Launch resolve(){
    HMODULE mod=GetModuleHandleW(L"cudart64_12.dll");
    wchar_t path[32768];
    DWORD n=mod?GetModuleFileNameW(mod,path,32768):0;
    if(!n || n>=32740)return nullptr;
    auto cut=wcsrchr(path,L'\\');
    if(!cut)return nullptr;
    wcscpy_s(cut+1,32768-(cut+1-path),L"scan-native.dll");
    auto dll=LoadLibraryExW(path,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    return dll?reinterpret_cast<Launch>(GetProcAddress(dll,"scanOp")):nullptr;
}
// A negative result means nothing was submitted and the normal route applies.
static int run(const void* host,void** args,void* stream,size_t shared){
    if(!enabled() || stream || shared || !args || !host)return -1;
    const Op* op=nullptr;
    for(int i=0;i<count;i++)if(hosts[i]==host){op=ops+i;break;}
    if(!op)return -1;
    int id=op->kind;
    auto num=[&](int k){return *static_cast<const int*>(args[k]);};
    if(id<=10){
        int pos=(id>=2 && id<=4)?1:(id==10?3:2);
        int w=num(pos),h=num(pos+1);
        if(w<=0 || h<=0 || w>16384 || h>16384)return -1;
        if(id>=6 && id<=9 && (w!=num(4) || w<8 || h<8))return -1;
    }else{
        int n=num(id==11?2:1);
        if(n<=0 || n>100000000)return -1;
    }
    static Launch launch=resolve();
    if(!launch)return -1;
    // Conservative fence at the API boundary. Never replay a failed
    // in-place operation on a buffer which may already have been written.
    auto wait=reinterpret_cast<int(*)(void*)>(runtime("cudaStreamSynchronize"));
    int rc=wait(nullptr);
    if(!rc)rc=launch(id,op->bits,args,nullptr);
    if(!rc)rc=invoke("hipStreamSynchronize",static_cast<void*>(nullptr));
    record(op->name,rc);
    return rc;
}
}
