// Private Scan 01.00.00.50 NAFNet compatibility layer. Only the known runtime
// call site is handled here. Pass unrelated factories and exports through.
#include "shared.hpp"
#include <NvInfer.h>
#include <intrin.h>
#include <mutex>
#include <memory>
#include <objbase.h>
#pragma comment(lib,"ole32.lib")
using namespace nvinfer1;
static_assert(NV_TENSORRT_VERSION==100800);
#include "api.inc"
extern "C" IMAGE_DOS_HEADER __ImageBase;
static fs::path home(){
    auto p=localDir((HMODULE)&__ImageBase);
    if(p.filename()==L"mgx-test")p=p.parent_path();
    return p.parent_path()/L"runtime"/L"mgx";
}
static HMODULE original(){
    static HMODULE lib=LoadLibraryW((localDir((HMODULE)&__ImageBase)/L"bambu_nvinfer.dll").c_str());
    return lib;
}
static bool flag(const wchar_t* key) {
    wchar_t v[8]{};return GetEnvironmentVariableW(key,v,8)==1&&v[0]==L'1';
}
struct Client {
    std::mutex lock;
    HANDLE process=nullptr,map=nullptr,go=nullptr,done=nullptr;
    Frame* f=nullptr;
    int seq=0;
    void close(bool timeout=false) {
        if(process&&timeout)TerminateProcess(process,0x110);
        else if(f&&go){f->g=0;SetEvent(go);}
        if(f)UnmapViewOfFile(f);
        for(HANDLE x:{process,map,go,done})if(x)CloseHandle(x);
        process=map=go=done=nullptr;f=nullptr;
    }
    ~Client(){close();}
    bool wait() {
        HANDLE handles[]{process,done};
        DWORD status=WaitForMultipleObjects(2,handles,FALSE,60000);
        if(status==WAIT_OBJECT_0+1&&f->status==1)return true;
        record(home(),"worker unavailable wait=%lu state=%d",status,f->status);
        close(status==WAIT_TIMEOUT);return false;
    }
    bool start() {
        if(process&&WaitForSingleObject(process,0)==WAIT_TIMEOUT)return true;
        close();
        GUID guid{};wchar_t str[50]{};
        if(FAILED(CoCreateGuid(&guid))||!StringFromGUID2(guid,str,50))return false;
        std::wstring key=std::wstring(L"Local\\BambuScanMGX_")+str;
        map=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Frame),key.c_str());
        if(!map||GetLastError()==ERROR_ALREADY_EXISTS)return false;
        go=CreateEventW(nullptr,FALSE,FALSE,(key+L".go").c_str());
        if(!go||GetLastError()==ERROR_ALREADY_EXISTS)return false;
        done=CreateEventW(nullptr,FALSE,FALSE,(key+L".done").c_str());
        if(!done||GetLastError()==ERROR_ALREADY_EXISTS)return false;
        f=static_cast<Frame*>(MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,sizeof(Frame)));
        if(!f)return false;
        auto dir=home(),exe=dir/L"scan-mgx.exe";
        std::wstring cmd=L"\""+exe.wstring()+L"\" "+key+L" "+std::to_wstring(GetCurrentProcessId());
        STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
        if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,dir.c_str(),&si,&pi)){
            record(dir,"CreateProcess failed %lu",GetLastError());close();return false;
        }
        process=pi.hProcess;CloseHandle(pi.hThread);
        return wait();
    }
    bool run(int g,int w,int h,void const* input,void* output,cudaStream_t stream) {
        std::lock_guard<std::mutex> guard(lock);
        auto a=Clock::now();
        HMODULE rt=GetModuleHandleW(L"cudart64_12.dll");
        if(!rt)return false;
        auto sync=(int(*)(cudaStream_t))GetProcAddress(rt,"cudaStreamSynchronize");
        auto copy=(int(*)(void*,const void*,size_t,int))GetProcAddress(rt,"cudaMemcpy");
        if(!sync||!copy)return false;
        const size_t bytes=12ull*w*h;
        bool ok=false;
        if(!sync(stream)&&start()&&!copy(f->input,input,bytes,2)){
            f->g=g;f->w=w;f->h=h;f->status=0;f->seq=++seq;
            if(SetEvent(go)&&wait()&&!copy(output,f->output,bytes,1)){
                ok=true;
                if(seq<=5||f->loadUs||seq%50==0||flag(L"BAMBU_MGX_TRACE"))
                    record(home(),"G%d %dx%d seq=%d tiles=%d load_us=%d run_us=%d total_us=%d",
                        g,w,h,seq,f->tiles,f->loadUs,f->runUs,us(a));
            }
        }
        if(!ok) {
            // Scan immediately downloads the output even if enqueueV3 returns false.
            int rc=copy(output,input,bytes,3);
            record(home(),"G%d %dx%d inference failed, identity copy rc=%d",g,w,h,rc);
        }
        return ok;
    }
};
static bool named(char const* actual,char const* expected){return actual&&strcmp(actual,expected)==0;}
static bool known(char const* n){return named(n,"input")||named(n,"output");}
static Dims invalid(){Dims d{};d.nbDims=-1;return d;}
struct Context: IExecutionContext {
    struct Impl: VExecutionContextBase {
        IExecutionContext* owner;ICudaEngine* engine;int g;
        Dims shape=invalid();
        void const* x=nullptr;void* y=nullptr;
        IExecutionContext* getPImpl() noexcept override{return owner;}
        ICudaEngine const& getEngine() const noexcept override{return *engine;}
        bool setInputShape(char const* name,Dims const& d) noexcept override {
            shape=invalid();
            if(!named(name,"input")||d.nbDims!=4||d.d[0]!=1||d.d[1]!=3||
                d.d[2]<=0||d.d[2]>2048||d.d[3]<=0||d.d[3]>2048)return false;
            shape=d;return true;
        }
        Dims getTensorShape(const char* name)const noexcept override{return known(name)?shape:invalid();}
        bool allInputDimensionsSpecified() const noexcept override{return shape.nbDims==4;}
        bool setInputTensorAddress(const char* n,const void* data)noexcept override{
            if(!named(n,"input"))return false;x=data;return true;
        }
        bool setOutputTensorAddress(const char* n,void* data)noexcept override{
            if(!named(n,"output"))return false;y=data;return true;
        }
        bool setTensorAddress(const char* n,void* data)noexcept override{
            return setInputTensorAddress(n,data)||setOutputTensorAddress(n,data);
        }
        const void* getTensorAddress(const char* n)const noexcept override{return named(n,"input")?x:named(n,"output")?y:nullptr;}
        void* getOutputTensorAddress(const char* n)const noexcept override{return named(n,"output")?y:nullptr;}
        bool enqueueV3(cudaStream_t stream)noexcept override {
            if(!x||!y||shape.nbDims!=4)return false;
            try {
                static Client client;
                return client.run(g,int(shape.d[3]),int(shape.d[2]),x,y,stream);
            }catch(...){return false;}
        }
    } impl;
    Context(ICudaEngine* engine,int g) {mImpl=&impl;impl.owner=this;impl.engine=engine;impl.g=g;}
};
struct Engine: ICudaEngine {
    struct Impl: VCudaEngineBase {
        ICudaEngine* owner;int g;
        ICudaEngine* getPImpl()noexcept override{return owner;}
        const char* getName()const noexcept override{return g==1?"MIGraphX G1":"MIGraphX G2";}
        int32_t getNbIOTensors()const noexcept override{return 2;}
        const char* getIOTensorName(int32_t i)const noexcept override{return i==0?"input":i==1?"output":nullptr;}
        Dims getTensorShape(char const* n)const noexcept override{
            if(!known(n))return invalid();return Dims4(1,3,-1,-1);
        }
        TensorIOMode getTensorIOMode(const char* n)const noexcept override{
            return named(n,"input")?TensorIOMode::kINPUT:named(n,"output")?TensorIOMode::kOUTPUT:TensorIOMode::kNONE;
        }
        DataType getTensorDataType(const char*)const noexcept override{return DataType::kFLOAT;}
        IExecutionContext* createExecutionContext(ExecutionContextAllocationStrategy strategy)noexcept override{
            if(strategy!=ExecutionContextAllocationStrategy::kSTATIC)return nullptr;
            return new(std::nothrow) Context(owner,g);
        }
    } impl;
    explicit Engine(int g){mImpl=&impl;impl.owner=this;impl.g=g;}
};
struct Runtime: IRuntime {
    struct Impl: VRuntimeBase {
        IRuntime* owner;ILogger* logger;
        IRuntime* getPImpl()noexcept override{return owner;}
        ILogger* getLogger()const noexcept override{return logger;}
        IPluginRegistry& getPluginRegistry()noexcept override{
            return *((IPluginRegistry*(*)())GetProcAddress(original(),"getPluginRegistry"))();
        }
        ICudaEngine* deserializeCudaEngine(void const* data,size_t size)noexcept override {
            try {
                int g=0;
                if(size==47751692&&digest(data,size)=="ac74698137f45eff449994c0246e75822ba9d720c281329b77f7ddc876c9e11d")g=1;
                if(size==59092460&&digest(data,size)=="2ad2428f33160e698ef2452e241e22dd6e61015e38f99ee8118582e5f6430374")g=2;
                if(!g){record(home(),"unrecognized engine size=%zu, rejected",size);return nullptr;}
                record(home(),"recognized image_HQ G%d, backend=MIGraphX",g);
                return new(std::nothrow) Engine(g);
            }catch(...){return nullptr;}
        }
    } impl;
    explicit Runtime(void* logger){mImpl=&impl;impl.owner=this;impl.logger=static_cast<ILogger*>(logger);}
};
extern "C" void* scanCreate(void* logger,int32_t version)noexcept {
    try {
        auto pc=reinterpret_cast<uintptr_t>(_ReturnAddress());
        auto rc=reinterpret_cast<uintptr_t>(GetModuleHandleW(L"rc_super_resolution.dll"));
        bool scan=rc&&pc-rc==0x50ec;
        bool test=GetModuleHandleW(L"scan-test.exe")!=nullptr&&flag(L"BAMBU_MGX_TEST");
        if(version==NV_TENSORRT_VERSION&&(scan||test)&&!flag(L"BAMBU_MGX_DISABLE")){
            record(home(),"factory=%s version=%d",scan?"NAFNet":"test",version);
            return new(std::nothrow) Runtime(logger);
        }
        auto factory=(void*(*)(void*,int32_t))GetProcAddress(original(),"createInferRuntime_INTERNAL");
        return factory?factory(logger,version):nullptr;
    }catch(...){return nullptr;}
}
