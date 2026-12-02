#include <QApplication>

#include "ui/diary_main_window.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("PersonalizedTravelSystem-Diary");
    travel::ui::DiaryMainWindow win;
    win.show();
    return app.exec();
}
