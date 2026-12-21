// Local, presentation-only extension for the Chinese configuration dialog.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <setupapi.h>
#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QEvent>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonDocument>
#include <QtCore/QSet>
#include <QtCore/QTimer>
#include <QtGui/QGenericPlugin>
#include <QtGui/QPainter>
#include <QtWidgets/QLabel>

namespace {
const QString model = QStringLiteral("AMD Radeon RX 9060 XT");
struct Adapter {
    QString driver, software, instanceHash;
};

QString registryText(HKEY key, const wchar_t *name) {
    wchar_t data[256]{};
    DWORD bytes = sizeof(data);
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, data, &bytes) != ERROR_SUCCESS)
        return {};
    return QString::fromWCharArray(data).trimmed();
}

// Read only present devices. Ignore virtual monitors and stale registry entries.
Adapter findAdapter() {
    constexpr GUID display = {0x4d36e968,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}};
    auto list = SetupDiGetClassDevsW(&display, nullptr, nullptr, DIGCF_PRESENT);
    if (list == INVALID_HANDLE_VALUE) return {};
    Adapter result;
    SP_DEVINFO_DATA dev{sizeof(dev)};
    for (DWORD i=0; SetupDiEnumDeviceInfo(list, i, &dev); ++i) {
        wchar_t id[512]{};
        if (!SetupDiGetDeviceInstanceIdW(list, &dev, id, 512, nullptr)) continue;
        const auto instance = QString::fromWCharArray(id).toUpper();
        if (!instance.startsWith("PCI\\VEN_1002&DEV_7590")) continue;
        auto key = SetupDiOpenDevRegKey(list, &dev, DICS_FLAG_GLOBAL, 0, DIREG_DRV, KEY_QUERY_VALUE);
        if (key == INVALID_HANDLE_VALUE) continue;
        const auto name = registryText(key, L"DriverDesc");
        const auto driver = registryText(key, L"DriverVersion");
        const auto software = registryText(key, L"RadeonSoftwareVersion");
        RegCloseKey(key);
        if (name != model || driver.isEmpty()) continue;
        if (!result.driver.isEmpty()) { result = {}; break; } // ambiguous multi-GPU
        const auto hash = QCryptographicHash::hash(instance.toUtf8(), QCryptographicHash::Sha256);
        result = {driver, software, QString::fromLatin1(hash.toHex())};
    }
    SetupDiDestroyDeviceInfoList(list);
    return result;
}

bool matchesCapture(const Adapter &gpu) {
    QFile file(QCoreApplication::applicationDirPath() + "/../tests/s1-ir.json");
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto data = QJsonDocument::fromJson(file.readAll()).object();
    const auto points = data["pointsObserved"].toArray();
    if (data["gpu"].toString() != model || data["driver"].toString() != gpu.driver ||
        data["deviceInstanceSha256"].toString() != gpu.instanceHash ||
        data["mode"].toString() != "S1 infrared speckle" || points.size() != 2 ||
        points[0].toInt() <= 0 || points[1].toInt() <= points[0].toInt()) return false;
    const auto modules = data["modules"].toObject();
    for (auto name : {L"Bambu Scan.exe", L"cudart64_12.dll", L"nvcuda.dll", L"amdhip64_7.dll"}) {
        const auto handle = GetModuleHandleW(name);
        wchar_t path[32768];
        if (!handle || !GetModuleFileNameW(handle, path, 32768)) return false;
        QFile dll(QString::fromWCharArray(path));
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!dll.open(QIODevice::ReadOnly) || !hash.addData(&dll) ||
            hash.result().toHex() != modules[QString::fromWCharArray(name)].toString().toLatin1()) return false;
    }
    return true;
}

struct Row {
    QLabel *value, *note, *status;
    explicit Row(QWidget *w) :
        value(w->findChild<QLabel*>("config_detect_row_value")),
        note(w->findChild<QLabel*>("config_detect_row_feedback")),
        status(w->findChild<QLabel*>("config_detect_row_status")) {}
    bool complete() const {return value && note && status;}
};

bool passed(const QPixmap &icon) {
    if (icon.isNull()) return false;
    const auto img = icon.toImage().scaled(1,1,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    const auto c = img.pixelColor(0,0);
    return c.alpha()>40 && c.green()>c.red()+35 && c.green()>c.blue()+35;
}

void diagnostic(const QString &message) {
    if (!qEnvironmentVariableIsSet("SCANAMD_DEBUG")) return;
    QFile log(QCoreApplication::applicationDirPath() + "/../build/gpu-panel.log");
    if (log.open(QIODevice::Append)) log.write(message.toUtf8() + "\n");
}
QPixmap summaryCheck(const QLabel *label) {
    const auto scale = label->devicePixelRatioF();
    QPixmap result(QSize(40,40) * scale);
    result.setDevicePixelRatio(scale);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(51,173,0));
    painter.drawEllipse(QRectF(2,2,36,36));
    painter.setPen(QPen(QColor(36,36,36),3.5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    painter.drawPolyline(QPolygonF{QPointF(12,20),QPointF(18,26),QPointF(28,15)});
    return result;
}

void updatePanel(QWidget *container) {
    QWidget *card = nullptr, *driver = nullptr;
    QPixmap check;
    bool othersPass = true;
    QSet<QString> otherRows{"操作系统","处理器","内存","磁盘剩余空间","电源"};
    for (auto w : container->findChildren<QWidget*>("config_detect_row")) {
        if (!w->isVisible()) continue;
        const auto label = w->findChild<QLabel*>("config_detect_row_name");
        if (!label) return;
        if (label->text() == "显卡") card = w;
        else if (label->text() == "显卡驱动") driver = w;
        else {
            if (!otherRows.remove(label->text())) othersPass = false;
            auto status = w->findChild<QLabel*>("config_detect_row_status");
            if (!status || !passed(status->pixmap())) othersPass = false;
            else check = status->pixmap();
        }
    }
    if (!card || !driver) return;
    Row gpu(card), drv(driver);
    if (!gpu.complete() || !drv.complete() ||
        gpu.value->text() != model + " [ZLUDA] / 16 GB" ||
        gpu.note->text() != "显卡性能低于推荐配置" || drv.value->text() != "未知" ||
        drv.note->text() != "无法获取显卡驱动版本") return;
    const auto display = findAdapter();
    if (display.driver.isEmpty()) return;
    const bool verified = matchesCapture(display);
    diagnostic(QString("AMD %1, Windows %2, capture %3, all other rows passed %4")
               .arg(display.software,display.driver).arg(verified).arg(othersPass && otherRows.empty()));
    const auto original = QStringLiteral("拓竹原版检测\n显卡性能低于推荐配置\n无法获取显卡驱动版本\n"
                                        "原版按 NVIDIA CUDA 环境检测，移植版使用 ZLUDA 和 AMD HIP。");
    const auto version = display.software.isEmpty() ? "Windows " + display.driver :
                         "AMD " + display.software + " / Windows " + display.driver;
    drv.value->setText(version);
    drv.value->setToolTip(original);
    auto feedback = drv.note->parentWidget();
    for (auto link : feedback->findChildren<QLabel*>())
        if (link != drv.note && link->text().contains("去更新")) link->hide();
    if (!verified || check.isNull()) {
        drv.note->setText("此配置尚未验证，请重新测试红外采集");
        return;
    }
    const auto hint = QStringLiteral("本机曾实测通过 S1 红外散斑采集，未验证全部模式。\n\n") + original;
    gpu.value->setText(model + " / 16 GB");
    gpu.note->setText("显卡符合要求（本机红外散斑实测）");
    gpu.note->setStyleSheet("color: #77c854; background: transparent;");
    feedback->setStyleSheet("background: transparent; border: none;");
    drv.note->setText("移植版使用 ZLUDA 和 AMD HIP");
    drv.note->setStyleSheet("color: #aaaaaa; background: transparent;");
    for (auto indicator : feedback->findChildren<QLabel*>()) {
        if (indicator->pixmap().isNull()) continue;
        for (auto info : gpu.note->parentWidget()->findChildren<QLabel*>()) {
            if (!info->pixmap().isNull()) indicator->setPixmap(info->pixmap());
        }
    }
    for (auto row : {gpu, drv}) {
        row.status->setPixmap(check);
        row.status->setToolTip(hint);
        row.value->setToolTip(hint);
        row.note->setToolTip(hint);
    }
    auto summary = container->findChild<QLabel*>("config_detect_summary_text");
    auto icon = container->findChild<QLabel*>("config_detect_summary_icon");
    if (otherRows.empty() && othersPass && summary && icon && summary->text()=="部分配置低于最低配置") {
        summary->setText("本机符合红外散斑采集要求（移植版）");
        summary->setToolTip("原版检测结果为“部分配置低于最低配置”。\n" + hint);
        icon->setPixmap(summaryCheck(icon));
        icon->setToolTip(summary->toolTip());
    }
}

class Observer final : public QObject {
public:
    Observer() { QCoreApplication::instance()->installEventFilter(this); }
    bool eventFilter(QObject *obj, QEvent *event) override {
        if (event->type() != QEvent::Show && event->type() != QEvent::LayoutRequest) return false;
        const auto name = obj->objectName();
        if (name != "config_detect_container" && name != "config_detect_list" &&
            name != "config_detect_summary" && name != "config_detect_row_value") return false;
        QWidget *panel = qobject_cast<QWidget*>(obj);
        while (panel && panel->objectName()!="config_detect_container") panel = panel->parentWidget();
        if (panel && !panel->property("scanamdPending").toBool()) {
            panel->setProperty("scanamdPending", true);
            QTimer::singleShot(0, panel, [panel]{
                panel->setProperty("scanamdPending", false);
                if (panel->isVisible()) updatePanel(panel);
            });
        }
        return false;
    }
};
} // namespace

class ScanAmdPlugin final : public QGenericPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QGenericPluginFactoryInterface_iid FILE "gpu_panel.json")
public:
    QObject *create(const QString &key, const QString &) override {
        if (key != "scanamd" || !QCoreApplication::applicationFilePath().endsWith("/Bambu Scan.exe", Qt::CaseInsensitive))
            return nullptr;
        diagnostic("Loaded");
        return new Observer;
    }
};

#include "gpu_panel.moc"
