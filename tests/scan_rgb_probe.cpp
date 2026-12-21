#define NOMINMAX
#include <windows.h>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLabel>
#include <QtCore/QTimer>
#include <QtCore/QEventLoop>
#include <QtGui/QPixmap>
#include <cstdio>
#include <vector>
#include <cstring>
#include <thread>
#include <atomic>
#include <cassert>
static void tick(int ms){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();}
int main(int argc,char** argv){
    QApplication app(argc,argv);
    QWidget pane;
    pane.setObjectName("ScanCameraImageContainer");
    pane.setAttribute(Qt::WA_DontShowOnScreen);
    pane.resize(400,300);
    QLabel cam(&pane);cam.setObjectName("label_camera_image");cam.resize(400,300);
    QPixmap p(400,300);p.fill(Qt::red);cam.setPixmap(p);
    auto rgb=GetModuleHandleW(L"scanrgb.dll");
    if(!rgb){puts("plugin absent");return 2;}
    auto compose=(const unsigned char*(*)(const unsigned char*,int,int))GetProcAddress(rgb,"S1PreviewNV12");
    assert(compose);
    const int w=640,h=480;
    std::vector<unsigned char> buf(w*h*3/2,128);
    memset(buf.data(),42,w*h);
    const auto ref=buf;
    assert(compose(buf.data(),w,h)==buf.data());
    pane.show(); tick(160);
    auto pic=compose(buf.data(),w,h);
    assert(pic!=buf.data() && pic[w*62+60]==82 && pic[w*h+w*31+60]==90 && pic[w*h+w*31+61]==240);
    assert(pic[w*241+320]==42 && pic[w*h+w*121+320]==128 && buf==ref);
    assert(compose(buf.data(),639,480)==buf.data());
    tick(760);
    assert(compose(buf.data(),w,h)==buf.data());
    puts("PASS bounds, intact input, red NV12, no preview when hidden or stale");
    HMODULE lib=LoadLibraryW(L"SKEncoder.dll");assert(lib);
    auto best=(int(*)())GetProcAddress(lib,"SKEncoderCreateBestType");
    auto create=(void*(*)(int))GetProcAddress(lib,"SKEncoderCreate");
    auto open=(int(*)(void*))GetProcAddress(lib,"SKEncoderOpen");
    auto send=(int(*)(void*,const unsigned char*,int,int))GetProcAddress(lib,"SKEncoderSendNv12Frame");
    auto get=(bool(*)(void*,unsigned char**,size_t*,int*,int*,int*))GetProcAddress(lib,"SKEncoderGetPacket");
    auto destroy=(void(*)(void*))GetProcAddress(lib,"SKEncoderDestroy");
    auto ctx=create(best());assert(ctx && open(ctx)==0);
    std::atomic<bool> done{};int n=0;
    auto f=fopen("build/s1-screen/probe.h264","wb");assert(f);
    std::thread receiver([&]{
        unsigned char* data=nullptr;size_t len=0;int a=0,b=0,c=0;
        for(;;){
            if(get(ctx,&data,&len,&a,&b,&c)){assert(b==w && c==h);fwrite(data,1,len,f);++n;}
            else if(done)break;
        }
    });
    for(int i=0;i<48;i++){
        p.fill(i<16?Qt::red:i<32?Qt::green:Qt::blue);
        cam.setPixmap(p);tick(70);
        assert(send(ctx,buf.data(),w,h)==0 && buf==ref);
    }
    tick(450);done=true;receiver.join();fclose(f);destroy(ctx);
    pane.hide();tick(10);assert(compose(buf.data(),w,h)==buf.data());
    printf("PASS encoded=%d input=48\n",n);
    return n>=44?0:3;
}
