// S1 test build only. Read the application's own camera pixmap on its GUI
// thread. Do not capture a desktop, window, or other control. Pass a small
// copy to the outgoing display encoder. The source camera frames stay intact.
#define NOMINMAX
#include <QtGui/QGenericPlugin>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLabel>
#include <QtGui/QImage>
#include <QtGui/QPixmap>
#include <QtCore/QFile>
#include <QtCore/QDateTime>
#include <mutex>
#include <algorithm>
#include <atomic>
#include <vector>
#include <cstring>
#include <windows.h>
namespace {
std::mutex lockFrame;
QImage thumbnail;
ULONGLONG changed=0;
std::atomic<unsigned> requests{};
void logRgb(const QByteArray& msg){
    if(!qEnvironmentVariableIsSet("BAMBU_S1_SCREEN_STATS"))return;
    QFile f(QCoreApplication::applicationDirPath()+"/../tests/audit/s1-live/rgb-"+QString::number(GetCurrentProcessId())+".log");
    if(f.open(QIODevice::Append))f.write(QDateTime::currentDateTime().toString("HH:mm:ss.zzz ").toUtf8()+msg+'\n');
}
void clearPreview(){
    std::lock_guard<std::mutex> guard(lockFrame);
    thumbnail=QImage();changed=0;
}
class CameraFeed final: public QObject {
    QPointer<QLabel> preview;
    QTimer timer;
    qint64 lastKey=0;
    unsigned count=0;
    bool empty=false;
    void observe(QWidget* widget){
        if(!widget || widget->objectName()!=QStringLiteral("label_camera_image"))return;
        auto label=qobject_cast<QLabel*>(widget);
        if(!label || label==preview)return;
        bool camera=false;
        for(QWidget *w=label->parentWidget();w;w=w->parentWidget()){
            auto n=w->objectName();
            if(n=="ScanCameraImageContainer" || n=="ScanCameraPreviewWidget" || n=="ScanCameraWidget" ||
               n=="ScanCameraContentWidget" || w->inherits("SubWinScanCameraWidget")){camera=true; break;}
        }
        if(!camera)return;
        preview=label;lastKey=0;empty=false;clearPreview();
        logRgb("bound camera label");
    }
    void refresh(){
        if(!preview || !preview->isVisible()){
            if(lastKey){clearPreview();lastKey=0;logRgb("inactive");}
            return;
        }
        QPixmap pix=preview->pixmap();
        if(pix.isNull() || pix.width()<32 || pix.height()<24){
            if(!empty)logRgb("waiting for camera pixmap");
            empty=true;lastKey=0;clearPreview();return;
        }
        if(pix.cacheKey()==lastKey)return;
        empty=false;lastKey=pix.cacheKey();
        QImage img=pix.toImage().scaled(384,270,Qt::KeepAspectRatio,Qt::FastTransformation).convertToFormat(QImage::Format_RGB32);
        if(img.isNull())return;
        {
            std::lock_guard<std::mutex> guard(lockFrame);
            thumbnail=img;changed=GetTickCount64();
        }
        if(++count<=3 || count%60==0)logRgb("cameraFrames="+QByteArray::number(count)+" source="+QByteArray::number(pix.width())+"x"+QByteArray::number(pix.height())+" compositeCalls="+QByteArray::number(requests.load()));
    }
public:
    CameraFeed(){
        QCoreApplication::instance()->installEventFilter(this);
        connect(&timer,&QTimer::timeout,this,[this]{refresh();});
        timer.start(55);
        logRgb("camera plugin ready");
    }
    bool eventFilter(QObject* obj,QEvent* event)override{
        if(event->type()==QEvent::Show && obj->isWidgetType())observe(static_cast<QWidget*>(obj));
        if(event->type()==QEvent::Hide && obj==preview.data()){clearPreview();lastKey=0;}
        return false;
    }
    ~CameraFeed(){clearPreview();}
};
inline unsigned char clip(int v){return static_cast<unsigned char>(std::clamp(v,0,255));}
}
// Return a per-thread copy valid until the next call on the same encoder thread.
// Nothing from this path is written to the project or retained as a file.
extern "C" __declspec(dllexport) const unsigned char* S1PreviewNV12(const unsigned char* src,int w,int h) noexcept{
    if(!src || w<320 || h<180 || w>4096 || h>4096 || (w&1) || (h&1))return src;
    try{
        ++requests;
        QImage img;
        {
            std::lock_guard<std::mutex> guard(lockFrame);
            if(!changed || GetTickCount64()-changed>700 || thumbnail.isNull())return src;
            img=thumbnail;
        }
        img=img.scaled((w/4)&~1,(h/4)&~1,Qt::KeepAspectRatio,Qt::FastTransformation);
        const int W=img.width()&~1,H=img.height()&~1;
        if(W<24 || H<16 || img.format()!=QImage::Format_RGB32)return src;
        thread_local std::vector<unsigned char> buf;
        const size_t wh=size_t(w)*h;
        buf.resize(wh+wh/2);
        memcpy(buf.data(),src,buf.size());
        auto dst=buf.data();
        const int left=std::max(8,(w/40)&~1),top=std::max(8,(h/16)&~1);
        for(int j=-2;j<H+2;j+=2){
            const auto* row0=j>=0 && j<H ? reinterpret_cast<const QRgb*>(img.constScanLine(j)):nullptr;
            const auto* row1=row0?reinterpret_cast<const QRgb*>(img.constScanLine(j+1)):nullptr;
            for(int i=-2;i<W+2;i+=2){
                const int off=(top+j)*w+left+i;
                auto* uv=dst+wh+(top+j)/2*w+left+i;
                if(!row0 || i<0 || i>=W){
                    dst[off]=dst[off+1]=dst[off+w]=dst[off+w+1]=220;
                    uv[0]=uv[1]=128;continue;
                }
                int r=0,g=0,b=0;
                for(int m=0;m<4;++m){
                    QRgb px=(m<2?row0:row1)[i+(m&1)];
                    int red=qRed(px),green=qGreen(px),blue=qBlue(px);
                    dst[off+(m/2)*w+(m&1)]=clip(16+((66*red+129*green+25*blue+128)>>8));
                    r+=red;g+=green;b+=blue;
                }
                uv[0]=clip(128+((-38*r-74*g+112*b+512)>>10));
                uv[1]=clip(128+((112*r-94*g-18*b+512)>>10));
            }
        }
        return dst;
    }catch(...){return src;}
}
class CameraPlugin final: public QGenericPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QGenericPluginFactoryInterface_iid FILE "scan_rgb.json")
public:
    QObject* create(const QString& key,const QString&)override{
        if(key!="scanrgb")return nullptr;
        auto app=QCoreApplication::applicationFilePath();
        if(!app.endsWith("/Bambu Scan.exe",Qt::CaseInsensitive) && !app.endsWith("/scan-rgb-probe.exe",Qt::CaseInsensitive))return nullptr;
        return new CameraFeed;
    }
};
#include "scan_rgb.moc"
