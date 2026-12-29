#include "mainwindow.h"
#include "core/language.h"
#include "ui/theme.h"
#include <QApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QFile>
#include <QGridLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

namespace {
using ms::localized;

QString legalText(const QString &name) {
    QFile file(QStringLiteral(":/legal/") + name);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(file.readAll());
}

// Use the links shipped with this exact build. Unpublished builds have no application archive.
struct Sources {
    QUrl project, application, base, serial;
};

Sources sourceLinks() {
    Sources links;
    QTextDocument doc;
    doc.setMarkdown(legalText("SOURCES.md"), QTextDocument::MarkdownNoHTML);
    for (auto block = doc.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QUrl url(it.fragment().charFormat().anchorHref());
            if (url.scheme() != "https") continue;
            if (url.host() == "github.com") {
                if (url.path().endsWith("/MultiSerial")) links.project = url;
                if (url.path().contains("/archive/") && url.path().endsWith(".tar.gz")) links.application = url;
            } else if (url.host() == "download.qt.io") {
                const QString suffix = QStringLiteral("-everywhere-src-%1.tar.xz").arg(QT_VERSION_STR);
                if (url.fileName() == "qtbase" + suffix) links.base = url;
                if (url.fileName() == "qtserialport" + suffix) links.serial = url;
            }
        }
    }
    return links;
}

QLabel *label(const QString &text, const char *role) {
    auto *result = new QLabel(text);
    result->setProperty("role", QString::fromLatin1(role));
    return result;
}

QPushButton *linkButton(const QString &text, const QUrl &url, ui::Icon icon, const char *role) {
    auto *button = new QPushButton(ui::icon(icon, ui::IconTone::Button), text);
    button->setProperty("role", QString::fromLatin1(role));
    button->setIconSize(QSize(15, 15));
    button->setAutoDefault(false);
    button->setEnabled(!url.isEmpty());
    button->setToolTip(url.toDisplayString());
    QObject::connect(button, &QPushButton::clicked, button, [button, url] {
        if (!QDesktopServices::openUrl(url))
            QMessageBox::information(button, localized("请在浏览器中打开", "Open in a browser"), url.toString());
    });
    return button;
}

QWidget *sourcePage(const Sources &links) {
    auto *page = new QFrame;
    page->setObjectName("aboutSources");
    auto *grid = new QGridLayout(page);
    grid->setContentsMargins(16, 4, 16, 4);
    grid->setColumnStretch(0, 1);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(0);
    const auto addRow = [&](int row, const QString &name, const QString &description, const QUrl &url) {
        if (row > 0) {
            auto *rule = new QFrame;
            rule->setObjectName("subtleRule");
            rule->setFixedHeight(1);
            grid->addWidget(rule, row - 1, 0, 1, 2);
        }
        auto *info = new QVBoxLayout;
        info->setContentsMargins(0, 10, 0, 10);
        info->setSpacing(3);
        info->addWidget(label(name, "section"));
        info->addWidget(label(description, "muted"));
        grid->addLayout(info, row, 0, Qt::AlignVCenter);
        grid->setRowStretch(row, 1);
        if (!url.isEmpty()) {
            auto *download = linkButton(localized("下载源码", "Download"), url, ui::Icon::Download, "secondary");
            download->setAccessibleName(name + " " + download->text());
            grid->addWidget(download, row, 1, Qt::AlignRight | Qt::AlignVCenter);
        } else {
            grid->addWidget(label(localized("未发布", "Unpublished"), "muted"), row, 1, Qt::AlignCenter);
        }
    };
    addRow(0, "MultiSerial", links.application.isEmpty()
                             ? localized("开发构建，请向分发者索取源码", "Development build. Ask the distributor for source.")
                             : localized("应用程序与构建脚本", "Application and build scripts"), links.application);
    addRow(2, "Qt Base", localized("核心库、图形界面、控件与网络", "Core, GUI, Widgets and Network"), links.base);
    addRow(4, "Qt Serial Port", localized("串口通信模块", "Serial communication module"), links.serial);
    return page;
}

QTextBrowser *documentPage(const QString &resource) {
    auto *view = new QTextBrowser;
    view->setFrameShape(QFrame::NoFrame);
    view->setOpenLinks(false);
    QObject::connect(view, &QTextBrowser::anchorClicked, view, [view](const QUrl &url) {
        if (url.scheme() == "https" && !QDesktopServices::openUrl(url))
            QMessageBox::information(view, localized("请在浏览器中打开", "Open in a browser"), url.toString());
    });
    const QString text = legalText(resource);
    if (text.isEmpty()) {
        view->setPlainText(localized("无法读取 %1，请检查程序目录中的许可文件。",
                                     "Cannot read %1. Check the notices beside the executable.").arg(resource));
    } else if (resource == "notices.md") {
        const int index = ms::uiLanguage() == ms::UiLanguage::English ? 1 : 0;
        const auto sections = text.split(QStringLiteral("<!-- English -->"));
        view->document()->setMarkdown(sections.size() == 2 ? sections.at(index) : text, QTextDocument::MarkdownNoHTML);
        // Qt's Markdown parser defaults to saturated blue even on a dark background.
        QList<QTextEdit::ExtraSelection> links;
        for (auto block = view->document()->begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const auto part = it.fragment();
                if (!part.charFormat().isAnchor()) continue;
                QTextEdit::ExtraSelection link;
                link.cursor = QTextCursor(block);
                link.cursor.setPosition(part.position());
                link.cursor.setPosition(part.position() + part.length(), QTextCursor::KeepAnchor);
                link.format.setForeground(QColor(ui::railColors().accent));
                link.format.setFontUnderline(true);
                links.append(link);
            }
        }
        view->setExtraSelections(links);
    } else {
        view->setPlainText(text);
    }
    view->document()->setDocumentMargin(14);
    view->moveCursor(QTextCursor::Start);
    return view;
}
} // namespace

void MainWindow::showAbout() {
    QDialog dialog(this);
    dialog.setObjectName("aboutDialog");
    dialog.setWindowTitle(ms::localized("关于", "About"));
    dialog.resize(548, 390);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(18, 16, 18, 14);
    layout->setSpacing(14);

    const auto links = sourceLinks();
    auto *header = new QHBoxLayout;
    header->setSpacing(12);
    auto *logo = new QLabel;
    logo->setPixmap(windowIcon().pixmap(44, 44));
    header->addWidget(logo);
    auto *identity = new QVBoxLayout;
    identity->setSpacing(3);
    auto *name = new QHBoxLayout;
    name->setSpacing(10);
    name->addWidget(label(QApplication::applicationDisplayName(), "heading"));
    auto *version = label(ms::localized("版本 V%1", "Version V%1").arg(QCoreApplication::applicationVersion()), "muted");
    version->setObjectName("aboutVersion");
    name->addWidget(version);
    name->addStretch();
    identity->addLayout(name);
    identity->addWidget(label(QStringLiteral("© MultiCOMLab  ·  GPL-3.0-only"), "muted"));
    header->addLayout(identity, 1);
    header->addWidget(linkButton(ms::localized("项目主页", "Project home"), links.project, ui::Icon::External, "quiet"));
    layout->addLayout(header);

    auto *tabs = new QTabWidget;
    tabs->setObjectName("aboutTabs");
    tabs->addTab(sourcePage(links), ms::localized("源代码", "Source code"));
    tabs->addTab(documentPage("notices.md"), ms::localized("第三方声明", "Third-party notices"));
    tabs->addTab(documentPage("GPL.txt"), "GPL v3");
    tabs->addTab(documentPage("LGPL.txt"), "LGPL v3");
    layout->addWidget(tabs, 1);

    auto *footer = new QHBoxLayout;
    auto *notice = label(ms::localized(
        "本程序使用 Qt %1，按 GNU LGPL v3 授权。\nQt © The Qt Company Ltd. 及其他贡献者。",
        "This app uses Qt %1 under GNU LGPL v3.\nQt © The Qt Company Ltd. and other contributors.")
        .arg(QString::fromLatin1(qVersion())), "muted");
    notice->setObjectName("qtNotice");
    notice->setWordWrap(true);
    notice->setTextInteractionFlags(Qt::TextSelectableByMouse);
    footer->addWidget(notice, 1);
    auto *close = new QPushButton(ms::localized("关闭", "Close"));
    close->setDefault(true);
    close->setMinimumWidth(76);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    footer->addWidget(close);
    layout->addLayout(footer);
    dialog.exec();
}
