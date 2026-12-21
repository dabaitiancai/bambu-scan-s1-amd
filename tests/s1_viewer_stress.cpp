// Exercise an offscreen Qt context with deterministic synthetic geometry.
// No Bambu project data, input automation, device connection or network access.
#define NOMINMAX
#include <windows.h>
#include <QtGui/QGuiApplication>
#include <QtGui/QOffscreenSurface>
#include <QtGui/QOpenGLContext>
#include <QtGui/QOpenGLExtraFunctions>
#include <vector>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>

int main(int argc,char **argv) {
    QGuiApplication app(argc,argv);
    const int idle=argc==2 ? std::atoi(argv[1]) : 0;
    if(idle<0 || idle>3600) return 11;
    QSurfaceFormat fmt;
    fmt.setVersion(4,5);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    QOpenGLContext ctx;
    ctx.setFormat(fmt);
    if(!ctx.create()) return 1;
    QOffscreenSurface surface;
    surface.setFormat(ctx.format());
    surface.create();
    if(!ctx.makeCurrent(&surface)) return 2;
    auto g=ctx.extraFunctions();
    auto renderer=(const char*)g->glGetString(GL_RENDERER);
    printf("GL %s / %s\n",g->glGetString(GL_VERSION),renderer);
    if(!renderer || !strstr(renderer,"llvmpipe") || GetModuleHandleW(L"atio6axx.dll")) return 3;
    const char *vs=R"(#version 450 core
        layout(location=0) in vec3 position;
        uniform vec4 transform;
        out vec3 colour;
        void main(){
            vec2 r=mat2(transform.x,transform.y,-transform.y,transform.x)*position.xz;
            gl_Position=vec4((r.x*0.65+transform.w)*transform.z,position.y*transform.z,r.y,1);
            colour=0.6+position*.48;
        })";
    const char *fs=R"(#version 450 core
        in vec3 colour;
        out vec4 pixel;
        void main(){pixel=vec4(colour,1);})";
    GLuint prog=g->glCreateProgram();
    GLint ok=0;
    for(auto source : {vs,fs}){
        GLuint shader=g->glCreateShader(source==vs?GL_VERTEX_SHADER:GL_FRAGMENT_SHADER);
        g->glShaderSource(shader,1,&source,nullptr);
        g->glCompileShader(shader);
        g->glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
        if(!ok){ char log[1024]={};g->glGetShaderInfoLog(shader,1024,nullptr,log);puts(log);return 4; }
        g->glAttachShader(prog,shader);
        g->glDeleteShader(shader);
    }
    g->glLinkProgram(prog);
    g->glGetProgramiv(prog,GL_LINK_STATUS,&ok);
    if(!ok) return 5;
    g->glUseProgram(prog);
    const auto loc=g->glGetUniformLocation(prog,"transform");
    if(loc<0) return 6;
    constexpr int W=1280,H=720,N=785190;
    GLuint fb=0,rb[2]={},vao=0,vbo=0;
    g->glGenFramebuffers(1,&fb);g->glBindFramebuffer(GL_FRAMEBUFFER,fb);
    g->glGenRenderbuffers(2,rb);
    for(int i=0;i<2;i++){
        g->glBindRenderbuffer(GL_RENDERBUFFER,rb[i]);
        g->glRenderbufferStorage(GL_RENDERBUFFER,i?GL_DEPTH_COMPONENT24:GL_RGBA8,W,H);
        g->glFramebufferRenderbuffer(GL_FRAMEBUFFER,i?GL_DEPTH_ATTACHMENT:GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb[i]);
    }
    if(g->glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return 7;
    g->glEnable(GL_DEPTH_TEST);
    g->glViewport(0,0,W,H);
    g->glGenVertexArrays(1,&vao);g->glBindVertexArray(vao);
    g->glGenBuffers(1,&vbo);g->glBindBuffer(GL_ARRAY_BUFFER,vbo);
    std::vector<float> v(N*3);
    for(int i=0;i<N;i++){
        double t=i*2.39996322973,y=2.*i/N-1,r=std::sqrt(1-y*y);
        v[3*i]=.79*r*std::cos(t);
        v[3*i+1]=.69*y;
        v[3*i+2]=.46*r*std::sin(t);
    }
    g->glBufferData(GL_ARRAY_BUFFER,v.size()*sizeof(float),v.data(),GL_STATIC_DRAW);
    g->glEnableVertexAttribArray(0);
    g->glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,0,nullptr);
    std::vector<unsigned> first(W*H),pixels(W*H),last(W*H);
    std::vector<double> ms;
    using clock=std::chrono::steady_clock;
    int minCount=W*H,maxCount=0;
    for(int i=0;i<=180;i++){
        auto start=clock::now();
        double t=(i%90)*(6.283185307179586/90);
        g->glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        g->glUniform4f(loc,cos(t),sin(t),1.+.22*sin(t),.23*sin(2*t));
        g->glDrawArrays(GL_POINTS,0,N);
        g->glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        if(g->glGetError()!=GL_NO_ERROR) return 8;
        ms.push_back(std::chrono::duration<double,std::milli>(clock::now()-start).count());
        int n=(int)std::count_if(pixels.begin(),pixels.end(),[](unsigned p){return p!=0;});
        if(n<10000 || n>W*H*.9 || pixels==last) return 9;
        minCount=std::min(n,minCount);maxCount=std::max(n,maxCount);
        if(i==0) first=pixels;
        if(i%90==0 && first!=pixels) return 10;
        if(i==90 && idle){
            printf("Holding the populated framebuffer idle for %d seconds\n",idle);
            fflush(stdout);
            g->glFinish();
            ctx.doneCurrent();
            for(int s=0;s<idle;s++){app.processEvents(); Sleep(1000);}
            if(!ctx.makeCurrent(&surface)) return 12;
            g->glBindFramebuffer(GL_FRAMEBUFFER,fb);
            g->glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
            if(g->glGetError()!=GL_NO_ERROR || first!=pixels || GetModuleHandleW(L"atio6axx.dll")) return 13;
            puts("PASS unchanged framebuffer on resume, AMD ICD absent");
        }
        last.swap(pixels);
    }
    std::sort(ms.begin(),ms.end());
    printf("PASS 181 frames of %d synthetic points, %dx%d, nonzero pixels %d..%d, 2 rotations with zoom/pan returned identical pixels; median %.2f ms, p95 %.2f ms incl. readback\n",N,W,H,minCount,maxCount,ms[90],ms[171]);
    g->glDeleteBuffers(1,&vbo);g->glDeleteVertexArrays(1,&vao);
    g->glDeleteRenderbuffers(2,rb);g->glDeleteFramebuffers(1,&fb);g->glDeleteProgram(prog);
    ctx.doneCurrent();
    return 0;
}
