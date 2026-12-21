// Isolated regression for the deployed S1 camera inset. No scanner or real images.
#define NOMINMAX
#include <windows.h>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLabel>
#include <QtCore/QTimer>
#include <QtCore/QEventLoop>
#include <QtGui/QPixmap>
#include <QtGui/QImage>
#include <atomic>
#include <thread>
#include <vector>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#define REQUIRE(x) do{if(!(x)){fprintf(stderr,"FAIL at %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
static void waitQt(int ms){
    QEventLoop ev;
    QTimer::singleShot(ms,&ev,&QEventLoop::quit);
    ev.exec();
}
int main(int argc,char **argv){
    QApplication application(argc,argv);
    QWidget pane;
    pane.setAttribute(Qt::WA_DontShowOnScreen);
    pane.setObjectName("ScanCameraImageContainer");
    QLabel preview(&pane);
    preview.setObjectName("label_camera_image");
    preview.resize(256,340);
    auto rgb=GetModuleHandleW(L"scanrgb.dll");
    REQUIRE(rgb);
    auto compose=(const unsigned char*(*)(const unsigned char*,int,int))GetProcAddress(rgb,"S1PreviewNV12");
    REQUIRE(compose);
    constexpr int W=640,H=960;
    std::vector<unsigned char> b(W*H*3/2,128);
    std::fill_n(b.data(),W*H,42);
    auto orig=b;
    auto empty=[&](){return compose(b.data(),W,H)==b.data();};
    REQUIRE(empty());
    pane.show();waitQt(125);REQUIRE(empty());
    QPixmap red(256,340);red.fill(Qt::red);
    preview.setPixmap(red);waitQt(140);
    REQUIRE(!empty());
    REQUIRE(compose(b.data(),W,H)[W*110+55]==82);
    preview.hide();waitQt(70);REQUIRE(empty());
    preview.show();waitQt(150);REQUIRE(!empty());
    waitQt(810);REQUIRE(empty());
    preview.clear();waitQt(120);REQUIRE(empty());
    puts("PASS empty, RGB, hide, show, stale, clear");
    auto lib=LoadLibraryW(L"SKEncoder.dll");
    REQUIRE(lib);
    auto best=(int(*)())GetProcAddress(lib,"SKEncoderCreateBestType");
    auto create=(void*(*)(int))GetProcAddress(lib,"SKEncoderCreate");
    auto open=(int(*)(void*))GetProcAddress(lib,"SKEncoderOpen");
    auto send=(int(*)(void*,const unsigned char*,int,int))GetProcAddress(lib,"SKEncoderSendNv12Frame");
    auto get=(bool(*)(void*,unsigned char**,size_t*,int*,int*,int*))GetProcAddress(lib,"SKEncoderGetPacket");
    auto destroy=(void(*)(void*))GetProcAddress(lib,"SKEncoderDestroy");
    REQUIRE(best && create && open && send && get && destroy && best()==3);
    auto ctx=create(3);REQUIRE(ctx && open(ctx)==0);
    FILE *encoded=fopen("build/coverage-s1/depth.h264","wb");
    FILE *reference=fopen("build/coverage-s1/expected-y.bin","wb");
    REQUIRE(encoded && reference);
    std::atomic<bool> done{false};int packets=0;
    std::thread sink([&]{
        unsigned char *packet=nullptr;size_t len=0;int k=0,w=0,h=0;
        for(;;){
            if(get(ctx,&packet,&len,&k,&w,&h)){
                REQUIRE(w==W && h==H && fwrite(packet,1,len,encoded)==len);
                ++packets;
            }else if(done)break;
            else Sleep(1);
        }
    });
    for(int n=0;n<48;++n){
        QImage gray(256,340,QImage::Format_Grayscale8);gray.fill(4);
        // Simulated laser stripes, four widths. A moving square identifies each frame.
        for(int y=0;y<340;y++)for(int x=0;x<256;x++){
            if(y>=116 && (y+x/3+n*2)%20<=n/12)gray.scanLine(y)[x]=n%2?190:62;
            if(y>=42 && y<78 && x>=16+4*n && x<44+4*n)gray.scanLine(y)[x]=247;
        }
        preview.setPixmap(QPixmap::fromImage(gray));waitQt(86);
        auto p=compose(b.data(),W,H);
        REQUIRE(p!=b.data() && b==orig && p[W*59+28]==220);
        for(int y=0;y<H;y++)for(int x=0;x<W;x++)
            if(x<14 || x>=178 || y<58 || y>=274)REQUIRE(p[y*W+x]==42);
        for(int k=W*H;k<W*H*3/2;k++)REQUIRE(p[k]==128);
        REQUIRE(fwrite(p,1,W*H,reference)==W*H);
        REQUIRE(send(ctx,b.data(),W,H)==0 && b==orig);
    }
    waitQt(550);done=true;sink.join();
    fclose(reference);fclose(encoded);destroy(ctx);
    REQUIRE(packets>=44 && packets<=48);
    preview.setPixmap(red);waitQt(150);
    REQUIRE(compose(b.data(),W,H)[W*110+55]==82);
    pane.hide();waitQt(80);REQUIRE(empty());
    printf("PASS RGB-depth-RGB, 256x340 to 640x960, intact source and background, AMF packets %d/48\n",packets);
}
