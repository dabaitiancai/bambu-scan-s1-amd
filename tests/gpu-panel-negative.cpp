// Standalone Qt test. Run from build with -platform offscreen, without a scanner.
#include "../src/gpu_panel.cpp"
#include <QtWidgets/QApplication>
#include <cstdio>
static QLabel *field(QWidget *parent, const char *name, const QString &text = {}) {
    auto label = new QLabel(text, parent);
    label->setObjectName(name);
    return label;
}
static QWidget *row(QWidget *parent, const char *title, const char *value, const char *message, Qt::GlobalColor color) {
    auto w = new QWidget(parent);
    w->setObjectName("config_detect_row");
    field(w, "config_detect_row_name", title);
    field(w, "config_detect_row_value", value);
    field(w, "config_detect_row_feedback", message);
    QPixmap mark(16,16);
    mark.fill(color);
    field(w, "config_detect_row_status")->setPixmap(mark);
    return w;
}
int main(int argc, char **argv) {
    QApplication application(argc, argv);
    QWidget panel;
    auto summary = field(&panel, "config_detect_summary_text", "部分配置低于最低配置");
    field(&panel, "config_detect_summary_icon");
    for (auto key : {"操作系统", "处理器", "内存", "磁盘剩余空间", "电源"})
        row(&panel,key,"OK","",Qt::green);
    Row gpu(row(&panel,"显卡","Other GPU / 16 GB","显卡性能低于推荐配置",Qt::yellow));
    Row driver(row(&panel,"显卡驱动","未知","无法获取显卡驱动版本",Qt::red));
    panel.show();
    application.processEvents();
    auto stillWarns = [&]{
        return !passed(gpu.status->pixmap()) && !passed(driver.status->pixmap())
            && summary->text()=="部分配置低于最低配置" && gpu.note->text()=="显卡性能低于推荐配置";
    };
    for (auto name : {"Other GPU / 16 GB", "AMD Radeon RX 9060 XT [ZLUDA] / 8 GB",
                      "AMD Radeon RX 9060 XT / 16 GB"}) {
        gpu.value->setText(name);
        updatePanel(&panel);
        if (!stillWarns() || driver.value->text()!="未知" || gpu.value->text()!=name) return 1;
    }
    puts("PASS other model, 8 GB variant, missing ZLUDA");
    gpu.value->setText("AMD Radeon RX 9060 XT [ZLUDA] / 16 GB");
    driver.note->setText("Driver error");
    updatePanel(&panel);
    if (!stillWarns() || driver.note->text()!="Driver error" || driver.value->text()!="未知") return 2;
    puts("PASS unexpected driver error kept");
    driver.note->setText("无法获取显卡驱动版本");
    auto display = findAdapter();
    if (display.driver.isEmpty()) return 3;
    auto changed = display;
    changed.driver += ".changed";
    if (matchesCapture(changed)) return 4;
    changed = display;
    changed.instanceHash = "different-machine";
    if (matchesCapture(changed)) return 5;
    updatePanel(&panel); // This process is not the Bambu Scan executable in the observation.
    if (!stillWarns() || !driver.value->text().contains(display.driver)
        || !driver.note->text().contains("尚未验证")) return 6;
    puts("PASS real AMD driver is shown, mismatched device / driver / program cannot pass");
    return 0;
}
