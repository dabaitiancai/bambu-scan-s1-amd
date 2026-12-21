#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <gl/GL.h>
#pragma comment(lib, "opengl32.lib")
#include <cstdint>
#include <atomic>

// HIP receives only its own graphics resources. The original CUDA runtime
// continues to dispatch kernels, with ZLUDA providing the CUDA driver.
static HMODULE hip() {
    static HMODULE h=[](){
        auto m=GetModuleHandleW(L"amdhip64_7.dll");
        if (!m) m=LoadLibraryExW(L"amdhip64_7.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m;
    }();
    return h;
}
static void record(const char *op, int rc) {
    static std::atomic<int> remaining(100);
    if(remaining.load()<=0 || remaining.fetch_sub(1)<=0) return;
    wchar_t path[1024];
    DWORD len=GetEnvironmentVariableW(L"BAMBU_AMD_LOG",path,1024);
    if (!len || len>=1024) return;
    FILE* fp=nullptr;
    if(!_wfopen_s(&fp,path,L"a")){
        fprintf(fp,"%lu %s = %d\n",GetCurrentProcessId(),op,rc);
        fclose(fp);
    }
}
template<typename... Args>
static int invoke(const char* op,Args... args) {
    auto fn=reinterpret_cast<int(*)(Args...)>(hip()?GetProcAddress(hip(),op):nullptr);
    int r=fn?fn(args...):801;
    record(op,r);
    return r;
}
#include <memory>
#include <new>
#include <cstring>
#pragma comment(lib, "gdi32.lib")
// SceneRenderer keeps the two textures mapped between frames. Commit on
// each write, as waiting for an unmap would delay display until shutdown.
struct Image {
    GLuint id;
    int width,height;
    bool depth,mapped;
    void *device;
    std::unique_ptr<unsigned char[]> pixels;
    HDC dc;
    HGLRC owner,shared;
    size_t pitch() const {return size_t(width)*4;}
    size_t bytes() const {return pitch()*height;}
    ~Image(){if(shared) wglDeleteContext(shared);}
    int upload(size_t offset=0,size_t length=0) {
        if(!length)length=bytes();
        if(offset>=bytes() || length>bytes()-offset || ((offset|length)&3))return 1;
        int rc=invoke("hipMemcpy",pixels.get()+offset,
                      static_cast<unsigned char*>(device)+offset,length,2);
        if(rc) return rc;
        auto prev=wglGetCurrentContext();
        auto prevDC=wglGetCurrentDC();
        bool switchContext=(prev!=owner);
        if(switchContext && (!shared || !wglMakeCurrent(dc,shared))) {
            record("makeCurrent",400); return 400;
        }
        if(!glIsTexture(id)){
            if(switchContext) wglMakeCurrent(prevDC,prev);
            return 400;
        }
        GLint old, align, row, skipRows, skipPixels, pbo=0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&old);
        glGetIntegerv(GL_UNPACK_ALIGNMENT,&align);
        glGetIntegerv(GL_UNPACK_ROW_LENGTH,&row);
        glGetIntegerv(GL_UNPACK_SKIP_ROWS,&skipRows);
        glGetIntegerv(GL_UNPACK_SKIP_PIXELS,&skipPixels);
        glGetIntegerv(0x88EF,&pbo); // GL_PIXEL_UNPACK_BUFFER_BINDING
        auto bind=reinterpret_cast<void(APIENTRY*)(GLenum, GLuint)>(wglGetProcAddress("glBindBuffer"));
        if(pbo && !bind) {
            if(switchContext) wglMakeCurrent(prevDC,prev);
            return 801;
        }
        if(pbo) bind(0x88EC,0);
        glPixelStorei(GL_UNPACK_ALIGNMENT,4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS,0);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
        glBindTexture(GL_TEXTURE_2D,id);
        // A partial write may start mid-line. Do not expose uninitialized
        // device memory from preceding or following pixels to OpenGL.
        while(length) {
            const auto col=offset%pitch();
            const auto span=(!col && length>=pitch())?length/pitch()*pitch():
                            (length<pitch()-col?length:pitch()-col);
            glTexSubImage2D(GL_TEXTURE_2D,0,GLint(col/4),GLint(offset/pitch()),
                            GLsizei(span>=pitch()?width:span/4),GLsizei(span>=pitch()?span/pitch():1),
                            depth?GL_RED:GL_RGBA,depth?GL_FLOAT:GL_UNSIGNED_BYTE,pixels.get()+offset);
            offset+=span;
            length-=span;
        }
        glBindTexture(GL_TEXTURE_2D,old);
        glPixelStorei(GL_UNPACK_ALIGNMENT,align);
        glPixelStorei(GL_UNPACK_ROW_LENGTH,row);
        glPixelStorei(GL_UNPACK_SKIP_ROWS,skipRows);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS,skipPixels);
        if(pbo) bind(0x88EC,pbo);
        auto err=glGetError();
        if(switchContext) {
            glFinish();
            if(!wglMakeCurrent(prevDC,prev)) return 400;
        }
        record("glUpload",err);
        return err?999:0;
    }
};
static std::atomic<const void*> linearFn{},surfaceFn{};
#ifdef BRIDGE_TEST
static const void* functions[4096];
static const char* names[4096];
static int count;
extern "C" __declspec(dllexport) const void* testFunction(int index,const char** name) {
    if(index<0 || index>=count) return nullptr;
    *name=names[index];
    return functions[index];
}
#endif
struct Dim {unsigned x,y,z;};
static FARPROC runtime(const char *name){
    return GetProcAddress(GetModuleHandleW(L"bambu_cudart.dll"),name);
}
#include "streams.h"
#include "native-dispatch.h"
extern "C" {
// ZLUDA preview.25 returns cudaErrorNotSupported for cuMemcpy2DAsync.
// Preserve ordering on the caller's actual CUDA stream. A ZLUDA stream
// is not a HIP handle. Leave invalid inputs to the original runtime.
int cudaMemcpy2DAsync(void *dst,size_t dp,const void *src,size_t sp,
                      size_t width,size_t height,int kind,void *stream) {
    static auto original=reinterpret_cast<decltype(&cudaMemcpy2DAsync)>(runtime("cudaMemcpy2DAsync"));
    static auto linear=reinterpret_cast<int(*)(void*,const void*,size_t,int,void*)>(runtime("cudaMemcpyAsync"));
    static auto sync=reinterpret_cast<int(*)(void*)>(runtime("cudaStreamSynchronize"));
    static auto copy=reinterpret_cast<int(*)(void*,size_t,const void*,size_t,size_t,size_t,int)>(runtime("cudaMemcpy2D"));
    if(!width || !height) return 0;
    if(!dst || !src || width>sp || width>dp || kind<0 || kind>4 ||
       height>SIZE_MAX/sp || height>SIZE_MAX/dp)
        return original(dst,dp,src,sp,width,height,kind,stream);
    static std::atomic<unsigned> calls(0);
    bool flat=(height==1 || (width==dp && width==sp));
    int rc;
    if(flat) rc=linear(dst,src,width*height,kind,stream);
    else {
        rc=sync(stream);
        if(!rc) rc=copy(dst,dp,src,sp,width,height,kind);
        // A device-to-device transfer on the default stream can return
        // before completion. Finish it before releasing the caller.
        if(!rc && (kind==3 || kind==4)) rc=sync(nullptr);
    }
    if(++calls<=3 || rc)record(flat?"copy2D linear":"copy2D pitched",rc);
    return rc;
}
// Use the paired linear output kernel that ships in embroidery.dll.
// Both implement identical unpacking (RGBA low 32, depth high 32).
void __cudaRegisterFunction(void** mod,const void* host,char* device,const char* name,int limit,
                            void* tid,void* bid,void* bdim,void* gdim,int* warp){
    auto fn=reinterpret_cast<decltype(&__cudaRegisterFunction)>(runtime("__cudaRegisterFunction"));
    fn(mod,host,device,name,limit,tid,bid,bdim,gdim,warp);
    scanhip::store(mod,host,name);
#ifdef BRIDGE_TEST
    if(count<4096){functions[count]=host;names[count++]=name;}
#endif
    if(name && strcmp(name,"_Z24UnpackRenderTargetKernelPyPhPfii")==0) linearFn=host;
    if(name && strcmp(name,"_Z31UnpackRenderTargetSurfaceKernelPKyyyii")==0) surfaceFn=host;
}
#ifdef BRIDGE_TEST
static std::atomic<unsigned> unloadCount{0};
__declspec(dllexport) unsigned testUnloads(){return unloadCount.load();}
#endif
void __cudaUnregisterFatBinary(void** mod){
    scanhip::release(mod);
    auto fn=reinterpret_cast<decltype(&__cudaUnregisterFatBinary)>(runtime("__cudaUnregisterFatBinary"));
    fn(mod);
#ifdef BRIDGE_TEST
    ++unloadCount;
#endif
}
int cudaLaunchKernel(const void *func,Dim grid,Dim block,void** args,size_t smem,void* stream) {
    static auto launch=reinterpret_cast<decltype(&cudaLaunchKernel)>(runtime("cudaLaunchKernel"));
    if(!func || func!=surfaceFn.load()){
        int direct=scanhip::run(func,args,stream,smem);
        if(direct>=0)return direct;
        int rc=launch(func,grid,block,args,smem,stream);
        if(rc) record("cudaLaunchKernel",rc);
        return rc;
    }
    if(!args || !linearFn.load()) return 801;
    auto color=*static_cast<Image**>(args[1]);
    auto depth=*static_cast<Image**>(args[2]);
    int w=*static_cast<int*>(args[3]),h=*static_cast<int*>(args[4]);
    if(!color || !depth || color->depth || !depth->depth || !color->mapped || !depth->mapped ||
       w!=color->width || h!=color->height || w!=depth->width || h!=depth->height) return 1;
    void* params[]={args[0],&color->device,&depth->device,&w,&h};
    int rc=scanhip::run(linearFn.load(),params,stream,0);
    if(rc<0)rc=launch(linearFn.load(),Dim{(unsigned(w)*h+255)/256,1,1},Dim{256,1,1},params,0,stream);
    record("unpack",rc);
    if(!rc) rc=invoke("hipDeviceSynchronize");
    if(!rc) rc=color->upload();
    if(!rc) rc=depth->upload();
    return rc;
}
#ifdef BRIDGE_TEST
__declspec(dllexport) const void* testSurfaceKernel(){return surfaceFn.load();}
#endif
int cudaGraphicsGLRegisterImage(Image** out,unsigned id,unsigned target,unsigned flags) {
    if(!out || target!=GL_TEXTURE_2D || flags!=2 || !wglGetCurrentContext() || !glIsTexture(id)) return 801;
    GLint old=0,w=0,h=0,fmt=0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&old);
    glBindTexture(target,id);
    glGetTexLevelParameteriv(target,0,GL_TEXTURE_WIDTH,&w);
    glGetTexLevelParameteriv(target,0,GL_TEXTURE_HEIGHT,&h);
    glGetTexLevelParameteriv(target,0,GL_TEXTURE_INTERNAL_FORMAT,&fmt);
    glBindTexture(target,old);
    record("width",w);record("height",h);record("format",fmt);
    if (w<=0 || h<=0 || w>32768 || h>32768) return 1;
    bool depth=fmt==0x822e; // GL_R32F
    if(!depth && fmt!=GL_RGBA && fmt!=GL_RGBA8) return 801;
    std::unique_ptr<Image> im(new(std::nothrow) Image{id,w,h,depth});
    if(!im) return 2;
    im->pixels.reset(new(std::nothrow) unsigned char[im->pitch()*h]);
    if(!im->pixels) return 2;
    im->owner=wglGetCurrentContext();
    im->dc=wglGetCurrentDC();
    im->shared=wglCreateContext(im->dc);
    if(im->shared && !wglShareLists(im->owner,im->shared)) {
        wglDeleteContext(im->shared);
        im->shared=nullptr;
    }
    int rc=invoke("hipMalloc",&im->device,im->bytes());
    if(!rc) *out=im.release();
    return rc;
}
int cudaGraphicsUnregisterResource(Image* r) {
    if(!r || r->mapped) return 400;
    int rc=invoke("hipFree",r->device);
    if(!rc) delete r;
    return rc;
}
static int prepareGraphicsTransition(int n,Image** resources,void* stream,bool mapping) {
    if(n<0 || (n && !resources))return 1;
    for(int i=0;i<n;i++){
        if(!resources[i])return 400;
        for(int j=0;j<i;j++)if(resources[j]==resources[i])return 400;
    }
    for(int i=0;i<n;i++)if(resources[i]->mapped==mapping)return 999;
    if(stream){
        // CUDA stream objects belong to the original runtime, not HIP.
        static auto sync=reinterpret_cast<int(*)(void*)>(runtime("cudaStreamSynchronize"));
        if(!sync)return 801;
        int rc=sync(stream);
        if(rc)return rc;
    }
    return 0;
}
int cudaGraphicsMapResources(int n,Image** resources,void* stream) {
    int rc=prepareGraphicsTransition(n,resources,stream,true);
    if(rc || !n)return rc;
    if(wglGetCurrentContext())glFinish();
    for(int i=0;i<n;i++) resources[i]->mapped=true;
    record("map",n);
    return 0;
}
int cudaGraphicsUnmapResources(int n,Image** resources,void* stream) {
    int rc=prepareGraphicsTransition(n,resources,stream,false);
    if(rc || !n)return rc;
    rc=invoke("hipDeviceSynchronize");
    if(!rc) for(int i=0;i<n;i++) resources[i]->mapped=false;
    return rc;
}
int cudaGraphicsSubResourceGetMappedArray(Image** out,Image* r,unsigned index,unsigned mip) {
    if(!out || !r || !r->mapped || index || mip) return 1;
    *out=r;
    record("mappedArray",0);
    return 0;
}
int cudaMemcpyToArray(Image* im,size_t x,size_t y,const void* src,size_t count,int kind) {
    if(!im || !im->mapped || x>=im->pitch() || y>=size_t(im->height) || ((x|count)&3))return 1;
    if(!count)return 0;
    const size_t offset=y*im->pitch()+x;
    if(!src || count>im->bytes()-offset)return 1;
    int rc=invoke("hipMemcpy",static_cast<unsigned char*>(im->device)+offset,src,count,kind);
    return rc?rc:im->upload(offset,count);
}
// Surface and array handles refer to the same live mapped image. No HIP
// surface handle crosses into CUDA. Only the unpack kernel consumes them.
struct ArrayDesc { int type; int padding; Image* arr; };
int cudaCreateSurfaceObject(Image** out,const ArrayDesc* desc) {
    if (!out || !desc || desc->type || !desc->arr || !desc->arr->mapped) return 1;
    *out=desc->arr;
    record("createSurface",0);
    return 0;
}
int cudaDestroySurfaceObject(Image* handle) {
    return handle?0:1;
}
}


#include "prototypes.h"
