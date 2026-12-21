#include "shared.hpp"
#include <NvInfer.h>
#include <memory>
#include <iostream>
#include <cmath>
#include <numeric>
using namespace nvinfer1;
using namespace std;
static fs::path root,app,out;
static HMODULE cuda,rt;
static void check(bool ok,const char* msg){if(!ok){cerr<<"FAIL "<<msg<<" last="<<GetLastError()<<endl;exit(5);}}
template<class F>static F fn(HMODULE m,const char* s){auto p=GetProcAddress(m,s);check(p!=nullptr,s);return (F)p;}
template<class... A>static void cu(const char* name,A... args){
    int rc=fn<int(*)(A...)>(cuda,name)(args...);
    if(rc)cerr<<name<<" rc="<<rc<<endl;
    check(rc==0,name);
}
static vector<char> read(const fs::path& file){
    vector<char> buf(fs::file_size(file));check(bool(ifstream(file,ios::binary).read(buf.data(),buf.size())),"read");return buf;
}
static void save(const string& file,const void* data,size_t n){check(bool(ofstream(out/file,ios::binary).write((const char*)data,n)),"save");}
static void report(string name,int cold,vector<int>& times){
    ofstream f(out/(name+".csv"));f<<"first_us,warm_us\n";
    for(int t:times)f<<cold<<","<<t<<"\n";
    sort(times.begin(),times.end());
    cout<<name<<" first="<<cold<<" median="<<times[times.size()/2]<<" p95="<<times[size_t(ceil(times.size()*.95))-1]<<" us"<<endl;
}
static void api(bool failure){
    SetEnvironmentVariableW(L"BAMBU_MGX_TEST",L"1");
    auto factory=fn<IRuntime*(*)(void*,int)>(rt,"createInferRuntime_INTERNAL");
    void *x=nullptr,*y=nullptr;cudaStream_t stream=nullptr;
    cu("cudaStreamCreate",&stream);
    cu("cudaMalloc",&x,size_t(512*512*12));cu("cudaMalloc",&y,size_t(512*512*12));
    for(int g=1;g<=2;g++){
        string tag="G"+to_string(g);
        auto data=read(app/"models"/tag/"image_HQ.model");
        unique_ptr<IRuntime> r(factory(nullptr,NV_TENSORRT_VERSION));check(bool(r),"factory");
        data[500]^=1;check(!r->deserializeCudaEngine(data.data(),data.size()),"altered blob");data[500]^=1;
        unique_ptr<ICudaEngine> e(r->deserializeCudaEngine(data.data(),data.size()));
        check(e&&e->getNbIOTensors()==2&&string(e->getName())=="MIGraphX "+tag,"deserialize");
        unique_ptr<IExecutionContext> c(e->createExecutionContext());r.reset();
        check(c&&!c->enqueueV3(stream)&&!c->setTensorAddress("unknown",x),"invalid binding");
        check(c->setTensorAddress("input",x)&&c->setTensorAddress("output",y),"bind");
        check(!c->setInputShape("input",Dims4(1,3,2049,2048))&&!c->setInputShape("input",Dims4(1,1,128,128))&&!c->enqueueV3(stream),"invalid shape");
        for(int s:{32,128,512}){
            string base=tag+"-"+to_string(s);
            check(c->setInputShape("input",Dims4(1,3,s,s)),"shape");
            for(int i=0;i<2;i++){
                string idx=to_string(s)+"-"+to_string(i);
                auto in=read(root/"build/mgx-test"/("input-"+idx+".bin"));vector<char> raw(in.size());
                check(in.size()==12*s*s,"fixture size");
                auto tick=[&](){
                    auto t=Clock::now();
                    cu("cudaMemcpyAsync",x,in.data(),in.size(),1,stream);
                    bool ok=c->enqueueV3(stream);
                    check(ok!=failure,"enqueue");
                    cu("cudaMemcpyAsync",raw.data(),y,raw.size(),2,stream);
                    cu("cudaStreamSynchronize",stream);
                    return us(t);
                };
                int cold=tick();
                if(failure){check(in==raw,"identity");cout<<"PASS worker failure identity"<<endl;return;}
                save("api-"+tag+"-"+idx+".bin",raw.data(),raw.size());
                if(!i){
                    auto prev=raw;vector<int> ts;
                    for(int j=0;j<24;j++){int v=tick();if(j>=4)ts.push_back(v);}
                    double worst=0;
                    for(size_t k=0;k<raw.size()/4;k++){
                        auto d=abs(((float*)raw.data())[k]-((float*)prev.data())[k]);
                        check(isfinite(d),"non-finite");worst=max(worst,double(d));
                    }
                    cout<<"repeat max_abs="<<worst<<endl;
                    check(worst<1e-5,"repeatability");report("api-"+base,cold,ts);
                }
            }
        }
    }
    cu("cudaFree",x);cu("cudaFree",y);cu("cudaStreamDestroy",stream);
    SetEnvironmentVariableW(L"BAMBU_MGX_TEST",nullptr);
    cout<<"PASS API"<<endl;
}
static void rcTest(bool full){
    auto rc=LoadLibraryW((app/"rc_super_resolution.dll").c_str());check(rc!=nullptr,"rc_super_resolution");
    auto ctor=fn<void*(*)(void*,const string&)>(rc,"??0NAFNet@IR@@QEAA@AEBV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@@Z");
    auto process=fn<void(*)(void*,const uint8_t*,uint8_t*,int,int)>(rc,"?process@NAFNet@IR@@QEAAXPEBEPEAEHH@Z");
    auto dtor=fn<void(*)(void*)>(rc,"??1NAFNet@IR@@QEAA@XZ");
    for(int alt=0;alt<=(full?1:0);alt++){
        alignas(16) uint8_t obj[64]={};
        auto path=alt?root/"build/mgx-test/alternate":app/"models";
        string label=alt?"alternate":"auto";
        if(alt)for(auto name:{"G1","G2"}){
            fs::create_directories(path/name);
            fs::copy_file(app/"models/G1/image_HQ.model",path/name/"image_HQ.model",fs::copy_options::overwrite_existing);
        }
        cout<<"starting NAFNet "<<label<<endl;
        ctor(obj,(path/"image_HQ.model").generic_string());
        cout<<"NAFNet init="<<int(obj[8])<<endl;check(obj[8]==1,"NAFNet ctor");
        for(int pat=0;pat<10;pat++){
            vector<uint8_t> a(128*128*3),b(a.size(),0xcd);
            uint32_t state=12345;
            for(int i=0;i<128;i++)for(int j=0;j<128;j++)for(int c=0;c<3;c++){
                state=state*1664525u+1013904223u;
                int scale=1<<(pat%5);
                a[(i*128+j)*3+c]=uint8_t(30+c*22+(pat<5?(i+j)/2:50*((i/11+j/15)%2))+(state>>24)%(2*scale+1)-scale);
            }
            process(obj,a.data(),b.data(),128,128);
            int changed=0;for(size_t i=0;i<a.size();i++)changed+=a[i]!=b[i];
            cout<<"pattern "<<pat<<" changed="<<changed<<endl;
            if(changed){
                save(label+"-src-"+to_string(pat)+".bin",a.data(),a.size());
                save(label+"-dst-"+to_string(pat)+".bin",b.data(),b.size());
            }
        }
        for(auto dims:vector<pair<int,int>>{{128,128},{512,512},{640,384},{2048,2048}}){
            int w=dims.first,h=dims.second;
            if(!full&&w>128)break;
            string tag="rc-"+label+"-"+to_string(w)+"x"+to_string(h);
            vector<uint8_t> x(w*h*3),y(x.size(),0xcd);
            for(int i=0;i<h;i++)for(int j=0;j<w;j++)for(int c=0;c<3;c++)
                x[(i*w+j)*3+c]=uint8_t(45+30*c+40*((i/14+j/8)%2)+(13*j+17*i+11*j*i+c*7)%7);
            auto tick=[&](){auto a=Clock::now();process(obj,x.data(),y.data(),w,h);return us(a);};
            int first=tick();
            auto prev=y;int changed=0;double mae=0;
            for(size_t i=0;i<x.size();i++){changed+=x[i]!=y[i];mae+=abs((int)x[i]-(int)y[i]);}
            cout<<tag<<" changed="<<changed<<"/"<<x.size()<<" MAE="<<(mae/x.size())<<endl;
            save(tag+".bin",y.data(),y.size());
            check(!all_of(y.begin(),y.end(),[](uint8_t a){return a==0xcd;}),"no pixels returned");
            vector<int> ts;
            int diff=0;
            for(int j=0;j<(w>=2048?5:12);j++){fill(y.begin(),y.end(),0x71);int t=tick();
                if(y!=prev)for(size_t k=0;k<y.size();k++)diff=max(diff,abs(int(y[k])-prev[k]));
                ts.push_back(t);}
            cout<<"repeat max_byte="<<diff<<endl;check(diff<=1,"NAFNet repeatability");
            report(tag,first,ts);
        }
        dtor(obj);
    }
    cout<<"PASS RC"<<endl;
}
int main(int argc,char** argv){
    SetErrorMode(SEM_NOGPFAULTERRORBOX|SEM_FAILCRITICALERRORS);
    root=fs::current_path();app=root/"app";out=root/"build/mgx-test";
    SetDllDirectoryW(app.c_str());
    string mode=argc>1?argv[1]:"all";
    cuda=LoadLibraryW((app/"cudart64_12.dll").c_str());check(cuda!=nullptr,"cudart");
    rt=LoadLibraryW(L"nvinfer_10.dll");check(rt!=nullptr,"nvinfer");
    cout<<"pid="<<GetCurrentProcessId()<<" loaded="<<localDir(rt)<<" mode="<<mode<<endl;
    unsigned char props[2048]{};cu("cudaGetDeviceProperties_v2",props,0);
    cout<<"GPU="<<props<<" major="<<*(int*)(props+0x168)<<endl;
    if(mode=="api"||mode=="all"||mode=="failure")api(mode=="failure");
    if(mode=="rc"||mode=="all"||mode=="quick")rcTest(mode!="quick");
    cout<<"PASS "<<mode<<endl;
}
