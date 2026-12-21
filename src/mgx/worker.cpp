// Dedicated process: the Windows ML distribution of MIGraphX must use its own HIP DLLs.
#include "shared.hpp"
#include <memory>
#include <map>
#include <cmath>
using P=void*;
static HMODULE hip,mg;
static fs::path dir;
static void require(bool ok,const char* label) {if(!ok)throw std::runtime_error(label);}
template<class... A> static void call(HMODULE mod,const char* name,A... args) {
    auto fn=reinterpret_cast<int(*)(A...)>(GetProcAddress(mod,name));
    require(fn!=nullptr,name);
    int rc=fn(args...);
    if(rc)throw std::runtime_error(std::string(name)+" rc="+std::to_string(rc));
}
#define MG(name,...) call(mg,"migraphx_" #name,__VA_ARGS__)
#define HIP(name,...) call(hip,"hip" #name,__VA_ARGS__)
template<class T=P,class... A> static T query(const char* name,A... args) {
    T val{};call(mg,name,&val,args...);return val;
}
#define GET(name,...) query("migraphx_" #name,__VA_ARGS__)
#define SIZE(name,...) query<size_t>("migraphx_" #name,__VA_ARGS__)
static void init(){
    std::ifstream cfg(dir/"provider.txt");std::string line;std::getline(cfg,line);
    auto ep=fs::u8path(line);
    require(ep.is_absolute() && fs::is_regular_file(ep/"migraphx_c.dll"),"Windows ML AMD EP missing");
    SetEnvironmentVariableW(L"HIP_PATH",ep.c_str());
    wchar_t sys[MAX_PATH]{};GetSystemDirectoryW(sys,MAX_PATH);
    SetEnvironmentVariableW(L"PATH",(ep.wstring()+L";"+sys).c_str());
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_USER_DIRS);
    require(AddDllDirectory(ep.c_str())!=nullptr,"provider directory");
    auto dll=[&](const char* file){
        auto m=LoadLibraryExW((ep/file).c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        require(m!=nullptr,file);return m;
    };
    hip=dll("amdhip64_7.dll");dll("migraphx.dll");dll("migraphx_gpu.dll");dll("migraphx_onnx.dll");mg=dll("migraphx_c.dll");
    HIP(SetDevice,0);
    char gpu[256]={};HIP(DeviceGetName,gpu,int(sizeof(gpu)),0);
    record(dir,"MIGraphX GPU 0 = %s",gpu);
    require(strstr(gpu,"9060 XT")!=nullptr,"cache requires RX 9060 XT");
}
static void checkFile(const fs::path& path,int g,int s){
    struct Key {int g,s;const char* sha;};
    static const Key keys[]={
#include "hashes.inc"
    };
    const char* expected=nullptr;
    for(auto k:keys)if(k.g==g&&k.s==s)expected=k.sha;
    require(expected,"size not provisioned");
    size_t n=fs::file_size(path);require(n>0&&n<(1ull<<30),"invalid graph size");
    HANDLE f=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(f!=INVALID_HANDLE_VALUE,"open graph");
    HANDLE map=CreateFileMappingW(f,nullptr,PAGE_READONLY,0,0,nullptr);CloseHandle(f);
    require(map!=nullptr,"map graph");
    void* p=MapViewOfFile(map,FILE_MAP_READ,0,0,0);CloseHandle(map);
    require(p!=nullptr,"read graph");
    auto hash=digest(p,n);UnmapViewOfFile(p);
    require(hash==expected,"graph checksum");
}
struct Graph {
    int s;
    P prog=nullptr,params=nullptr,input=nullptr;
    std::vector<P> alloc,arguments;
    size_t bytes;
    std::vector<float> packed;
    explicit Graph(int g,int side):s(side),bytes(size_t(3*s*s)*4) {
        std::string name="G"+std::to_string(g)+"-"+std::to_string(s)+".mxr";
        checkFile(dir/name,g,s);
        P options=query("migraphx_file_options_create");
        MG(file_options_set_file_format,options,"msgpack");
        // The worker runs in its own directory. ASCII basenames work on all Windows codepages.
        prog=GET(load,name.c_str(),options);MG(file_options_destroy,options);
        params=query("migraphx_program_parameters_create");
        P specs=GET(program_get_parameter_shapes,prog);
        auto count=SIZE(program_parameter_shapes_size,specs);
        require(count>0&&count<=8,"invalid parameters");
        std::vector<const char*> names(count);MG(program_parameter_shapes_names,names.data(),specs);
        for(auto key:names){
            P desc=GET(program_parameter_shapes_get,specs,key);
            size_t n=SIZE(shape_bytes,desc);require(n>0&&n<=(1ull<<31),"parameter size");
            P mem=nullptr;HIP(Malloc,&mem,n);alloc.push_back(mem);
            if(strcmp(key,"image")==0){require(n==bytes,"image size");input=mem;}
            P arg=GET(argument_create,desc,mem);
            arguments.push_back(arg);MG(program_parameters_add,params,key,arg);
        }
        MG(program_parameter_shapes_destroy,specs);
        require(input!=nullptr,"image missing");
    }
    void run(const float* x,float* y){
        HIP(Memcpy,input,x,bytes,1);
        P result=GET(program_run,prog,params);
        call(hip,"hipDeviceSynchronize");
        require(SIZE(arguments_size,result)==1,"result count");
        P arg=GET(arguments_get,result,size_t(0));
        P shape=GET(argument_shape,arg);
        const size_t *dims=nullptr,*strides=nullptr;size_t n=0,k=0;
        MG(shape_lengths,&dims,&n,shape);MG(shape_strides,&strides,&k,shape);
        require(n==4&&k==4&&dims[0]==1&&dims[1]==3&&dims[2]==s&&dims[3]==s&&SIZE(shape_bytes,shape)==bytes,"result shape");
        P data=GET(argument_buffer,arg);
        if(strides[1]==s*s&&strides[2]==s&&strides[3]==1)HIP(Memcpy,y,data,bytes,2);
        else {
            require(2*strides[1]+(s-1)*(strides[2]+strides[3])<bytes/4,"result strides");
            packed.resize(bytes/4);HIP(Memcpy,packed.data(),data,bytes,2);
            for(int c=0;c<3;c++)for(int i=0;i<s;i++)for(int j=0;j<s;j++)
                y[(c*s+i)*s+j]=packed[c*strides[1]+i*strides[2]+j*strides[3]];
        }
        MG(arguments_destroy,result);
    }
    ~Graph(){
        try {
            MG(program_parameters_destroy,params);
            for(P a:arguments)MG(argument_destroy,a);
            MG(program_destroy,prog);
            for(P p:alloc)HIP(Free,p);
        }catch(...){}
    }
};
struct Segment {int start;std::vector<float> weight;};
static std::vector<Segment> segments(int len,int s){
    // Anchor the last tile to the far edge, aligned to the 16-pixel encoder stride.
    // Normalize even when a short final step produces a three-way overlap.
    std::vector<Segment> result;
    int last=(std::max(0,len-s)+15)/16*16;
    for(int a=0;;a=std::min(a+448,last)){
        result.push_back({a,std::vector<float>(s,1.f)});
        if(a==last)break;
    }
    if(result.size()==1)return result;
    std::vector<float> sum(last+s,0.f);
    for(size_t k=0;k<result.size();k++){
        auto& r=result[k];
        int lo=k?s+result[k-1].start-r.start:0;
        int hi=k+1<result.size()?s+r.start-result[k+1].start:0;
        for(int i=0;i<s;i++){
            if(i<lo)r.weight[i]*=(i+0.5f)/lo;
            if(i>=s-hi)r.weight[i]*=(s-i-0.5f)/hi;
            sum[r.start+i]+=r.weight[i];
        }
    }
    for(auto& r:result)for(int i=0;i<s;i++)r.weight[i]/=sum[r.start+i];
    return result;
}
static void evaluate(Frame& f,std::map<int,std::unique_ptr<Graph>>& pool){
    const int g=f.g,w=f.w,h=f.h;
    require(valid(g,w,h),"shape outside Scan bounds");
    int m=std::max(w,h),s=m<=32?32:m<=128?128:512;
    auto& entry=pool[g*10000+s];f.loadUs=0;f.tiles=0;
    if(!entry){
        auto a=Clock::now();entry=std::make_unique<Graph>(g,s);f.loadUs=us(a);
        record(dir,"loaded G%d side=%d load_us=%d",g,s,f.loadUs);
    }
    auto a=Clock::now();
    if(w==s&&h==s){entry->run(f.input,f.output);f.tiles=1;}
    else {
        const auto rows=segments(h,s),cols=segments(w,s);
        auto reflect=[](int i,int len){int a=i%(2*len);return a<len?a:2*len-1-a;};
        std::vector<float> x(3*s*s),y(x.size());
        std::fill_n(f.output,3*w*h,0.f);
        for(auto& vert:rows){
            for(auto& horiz:cols){
                int top=vert.start,left=horiz.start;
                for(int c=0;c<3;c++)for(int i=0;i<s;i++){
                    auto row=f.input+(c*h+reflect(top+i,h))*w;
                    auto dst=x.data()+(c*s+i)*s;
                    int len=std::min(w-left,s);memcpy(dst,row+left,len*4);
                    for(int j=len;j<s;j++)dst[j]=row[reflect(left+j,w)];
                }
                entry->run(x.data(),y.data());++f.tiles;
                for(int c=0;c<3;c++)for(int i=0;i<std::min(h-top,s);i++){
                    float wy=vert.weight[i];
                    for(int j=0;j<std::min(w-left,s);j++)
                        f.output[(c*h+top+i)*w+left+j]+=wy*horiz.weight[j]*y[(c*s+i)*s+j];
                }
            }
        }
    }
    for(int i=0;i<3*w*h;i++)require(std::isfinite(f.output[i]),"nonfinite output");
    f.runUs=us(a);
}
int wmain(int argc,wchar_t** argv){
    if(argc!=3)return 2;
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    dir=localDir();
    std::wstring key=argv[1];HANDLE parent=OpenProcess(SYNCHRONIZE,FALSE,wcstoul(argv[2],nullptr,10));
    HANDLE map=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,key.c_str());
    HANDLE go=OpenEventW(SYNCHRONIZE,FALSE,(key+L".go").c_str());
    HANDLE done=OpenEventW(EVENT_MODIFY_STATE,FALSE,(key+L".done").c_str());
    if(!parent||!map||!go||!done)return 3;
    auto f=static_cast<Frame*>(MapViewOfFile(map,FILE_MAP_ALL_ACCESS,0,0,sizeof(Frame)));
    if(!f)return 4;
    try {
        init();f->status=1;SetEvent(done);
        HANDLE handles[]{parent,go};
        std::map<int,std::unique_ptr<Graph>> graphs;
        while(WaitForMultipleObjects(2,handles,FALSE,INFINITE)==WAIT_OBJECT_0+1){
            if(f->g==0)break;
            evaluate(*f,graphs);f->status=1;SetEvent(done);
        }
    } catch(const std::exception& ex){
        record(dir,"worker error %s",ex.what());f->status=-1;SetEvent(done);return 5;
    }
    UnmapViewOfFile(f);return 0;
}
