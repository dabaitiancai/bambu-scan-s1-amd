#include <windows.h>
#include <cstdio>
#include <vector>
#include <cstdint>
#include <cstring>
#include <gl/GL.h>
#include <thread>
#pragma comment(lib,"opengl32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")
struct Dim {unsigned x,y,z;};
struct Desc {int type;int pad;void *arr;};
#define TEST(x) do{int r=(x);if(r){printf("FAILED %s rc=%d\n",#x,r);exit(2);}}while(0)
#define CHECK(x) do{if(!(x)){printf("FAILED %s line %d\n",#x,__LINE__);exit(3);}}while(0)
int main(int argc,char** argv){
    const bool edges=argc==2 && strcmp(argv[1],"--edge")==0;
    const bool repeat=argc==2 && strcmp(argv[1],"--worker-repeat")==0;
    const bool direct=edges || repeat || (argc==2 && strcmp(argv[1],"--public-only")==0);
    setbuf(stdout,nullptr);
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    HWND win=CreateWindowA("STATIC","",WS_POPUP,0,0,32,32,0,0,GetModuleHandle(nullptr),nullptr);
    HDC dc=GetDC(win);
    PIXELFORMATDESCRIPTOR pf={sizeof(pf),1,PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,PFD_TYPE_RGBA,32};
    auto fmt=ChoosePixelFormat(dc,&pf);
    CHECK(fmt && SetPixelFormat(dc,fmt,&pf));
    HGLRC gl=wglCreateContext(dc);
    CHECK(gl && wglMakeCurrent(dc,gl));
    printf("GL %s\n",glGetString(GL_RENDERER));
    auto mod=LoadLibraryW(L"cudart64_12.dll");
    CHECK(mod);
#define FN(name,ret,...) auto name=reinterpret_cast<ret(*)(__VA_ARGS__)>(GetProcAddress(mod,#name)); CHECK(name)
    FN(cudaSetDevice,int,int);
    FN(cudaMalloc,int,void**,size_t);
    FN(cudaFree,int,void*);
    FN(cudaMemcpy,int,void*,const void*,size_t,int);
    FN(cudaGraphicsGLRegisterImage,int,void**,unsigned,unsigned,unsigned);
    FN(cudaGraphicsMapResources,int,int,void**,void*);
    FN(cudaGraphicsUnmapResources,int,int,void**,void*);
    FN(cudaGraphicsUnregisterResource,int,void*);
    FN(cudaGraphicsSubResourceGetMappedArray,int,void**,void*,unsigned,unsigned);
    FN(cudaCreateSurfaceObject,int,void**,const Desc*);
    FN(cudaDestroySurfaceObject,int,void*);
    FN(cudaMemcpyToArray,int,void*,size_t,size_t,const void*,size_t,int);
    FN(cudaLaunchKernel,int,const void*,Dim,Dim,void**,size_t,void*);
    auto testSurfaceKernel=reinterpret_cast<const void*(*)()>(GetProcAddress(mod,"testSurfaceKernel"));
    CHECK(direct || testSurfaceKernel);
    TEST(cudaSetDevice(0));
    CHECK(LoadLibraryW(L"embroidery.dll"));
    auto fn=direct?nullptr:testSurfaceKernel();
    CHECK(direct || fn);
    wchar_t path[MAX_PATH];GetModuleFileNameW(mod,path,MAX_PATH);
    printf("mode=%s runtime=%ls\n",direct?"public-only":"instrumented",path);
    int w=1023,h=513;
    const int n=w*h;
    GLuint tex[2];glGenTextures(2,tex);
    void *res[2],*arr[2],*surf[2],*packed;
    TEST(cudaMalloc(&packed,n*8));
    for(int i=0;i<2;i++){
        glBindTexture(GL_TEXTURE_2D,tex[i]);
        glTexImage2D(GL_TEXTURE_2D,0,i?0x822E:GL_RGBA,w,h,0,i?GL_RED:GL_RGBA,i?GL_FLOAT:GL_UNSIGNED_BYTE,nullptr);
        TEST(glGetError());
        TEST(cudaGraphicsGLRegisterImage(res+i,tex[i],GL_TEXTURE_2D,2));
        TEST(cudaGraphicsMapResources(1,res+i,nullptr));
        TEST(cudaGraphicsSubResourceGetMappedArray(arr+i,res[i],0,0));
        Desc d{0,0,arr[i]};
        TEST(cudaCreateSurfaceObject(surf+i,&d));
    }
    std::vector<uint64_t> host(n);
    std::vector<uint32_t> read(n);
    for(int j=direct?2:0;j<(repeat?122:3);j++){
        for(int i=0;i<n;i++) host[i]=(uint64_t(0x3f000000u+i+j)<<32)|(0xff000000u+i*3+j);
        TEST(cudaMemcpy(packed,host.data(),n*8,1));
        void *args[]={&packed,surf,surf+1,&w,&h};
        auto launch=[&]{TEST(cudaLaunchKernel(fn,Dim{64,33,1},Dim{16,16,1},args,0,nullptr));};
        if(!j) launch();
        if(j==1){ glFinish(); std::thread thread(launch);thread.join(); }
        auto copyPlanes=[&]{
            for(int i=0;i<2;i++){
                for(int k=0;k<n;k++) read[k]=uint32_t(host[k]>>(i*32));
                TEST(cudaMemcpyToArray(arr[i],0,0,read.data(),n*4,1));
            }
        };
        if(repeat && j%2){
            glFinish();
            std::thread worker([&]{
                TEST(cudaSetDevice(0));
                CHECK(!wglGetCurrentContext());
                copyPlanes();
                CHECK(!wglGetCurrentContext());
            });
            worker.join();
            CHECK(wglGetCurrentContext()==gl);
        }else if(j>=2){
            copyPlanes();
        }
        for(int i=0;i<2;i++){
            glBindTexture(GL_TEXTURE_2D,tex[i]);
            glGetTexImage(GL_TEXTURE_2D,0,i?GL_RED:GL_RGBA,i?GL_FLOAT:GL_UNSIGNED_BYTE,read.data());
            TEST(glGetError());
#ifdef SCAN_CAPTURE_167
            if(j==0){
                FILE* file = nullptr;
                if(fopen_s(&file,i ? "build/numeric389/167-high.bin" : "build/numeric389/167-low.bin","wb") || !file) return 9;
                bool complete = fwrite(read.data(),4,n,file)==size_t(n);
                if(fclose(file) || !complete) return 9;
            }
#endif
            for(int k=0;k<n;k++) if(read[k]!=uint32_t(host[k]>>(i*32))){
                printf("BAD frame=%d plane=%d index=%d %08x expected=%08x\n",j,i,k,read[k],uint32_t(host[k]>>(i*32)));
                return 4;
            }
        }
        printf("frame %d: %d pixels RGBA and R32F verified\n",j,n);
    }
    int issues=0;
    if(edges){
        FN(cudaStreamCreate,int,void**);
        FN(cudaStreamDestroy,int,void*);
        void *s=nullptr;
        TEST(cudaStreamCreate(&s));
        auto expect=[&](const char* name,int actual,int expected){
            printf("%s %s rc=%d expected=%d\n",actual==expected?"PASS":"FAIL",name,actual,expected);
            if(actual!=expected)++issues;
        };
        uint32_t marker=0xff2cc915;
        int offsetRc=cudaMemcpyToArray(arr[0],8,3,&marker,4,1);
        expect("partial color write",offsetRc,0);
        if(!offsetRc){
            glBindTexture(GL_TEXTURE_2D,tex[0]);
            glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,read.data());
            int bad=0;
            for(int k=0;k<n;k++)if(read[k]!=(k==w*3+2?marker:uint32_t(host[k])))++bad;
            expect("only requested pixel changed",bad,0);
        }
        expect("out of bounds",cudaMemcpyToArray(arr[0],w*4-2,h-1,&marker,4,1),1);
        expect("already mapped",cudaGraphicsMapResources(1,res,nullptr),999);
        void *dups[2]={res[0],res[0]};
        for(int i=0;i<2;i++)TEST(cudaDestroySurfaceObject(surf[i]));
        int dup=cudaGraphicsUnmapResources(2,dups,nullptr);
        expect("duplicate unmap",dup,400);
        if(dup)TEST(cudaGraphicsUnmapResources(1,res,nullptr));
        expect("not mapped",cudaGraphicsUnmapResources(1,res,nullptr),999);
        dup=cudaGraphicsMapResources(2,dups,nullptr);
        expect("duplicate map",dup,400);
        if(!dup)TEST(cudaGraphicsUnmapResources(1,res,nullptr));
        int m=cudaGraphicsMapResources(1,res,s);
        expect("non-default map",m,0);
        if(m)TEST(cudaGraphicsMapResources(1,res,nullptr));
        int u=cudaGraphicsUnmapResources(1,res,s);
        expect("non-default unmap",u,0);
        if(!u)TEST(cudaGraphicsMapResources(1,res,nullptr));
        TEST(cudaStreamDestroy(s));
    }
    for(int i=0;i<2;i++){
        if(!edges) TEST(cudaDestroySurfaceObject(surf[i]));
        TEST(cudaGraphicsUnmapResources(1,res+i,nullptr));
        TEST(cudaGraphicsUnregisterResource(res[i]));
    }
    TEST(cudaFree(packed));
    glDeleteTextures(2,tex);
    wglMakeCurrent(nullptr,nullptr);wglDeleteContext(gl);ReleaseDC(win,dc);DestroyWindow(win);
    if(issues){printf("issues=%d\n",issues);return 5;}
    puts("PASS");
}
