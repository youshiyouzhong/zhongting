/*
 * Fooyin
 * Copyright © 2023, Luke Taylor <luket@pm.me>
 *
 * Fooyin is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Fooyin is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Fooyin.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "aboutdialog.h"

#include <core/constants.h>
#include <gui/updatechecker.h>
#include <utils/settings/settingsmanager.h>
#include <gui/iconloader.h>
#include <utils/utils.h>

#include <QApplication>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSysInfo>

using namespace Qt::StringLiterals;

constexpr int IconSize = 256;

namespace {
QString compilerVersion()
{
#if defined(Q_CC_CLANG)
    return u"Clang "_s + QString::number(__clang_major__) + u"."_s + QString::number(__clang_minor__);
#elif defined(Q_CC_GNU)
    return u"GCC "_s + QLatin1String(__VERSION__);
#elif defined(Q_CC_MSVC)
    return u"MSVC "_s + QString::number(_MSC_VER);
#endif
    return u"<unknown compiler>"_s;
}

QString copyright()
{
    return u"终听 (zhongting) 基于 fooyin 开发，原始版权归 Luke Taylor 所有："
           "Copyright © 2022–2026, Luke Taylor. All rights reserved.<br/>"
           "<br/>"
           "本程序是自由软件，按 GPL 协议发布，源代码见 %1<br/>"
           "<br/>"
           "您应当已随程序收到 GNU 通用公共许可证副本，如果没有，请访问 %2"_s.arg(
               R"(<a href="https://github.com/youshiyouzhong/zhongting">GitHub</a>)"_L1,
               R"(<a href="http://www.gnu.org/licenses">http://www.gnu.org/licenses</a>)"_L1);
}

QString qtVersion()
{
    return u"基于 Qt %1（%2，%3）"_s.arg(QString::fromLatin1(QT_VERSION_STR), compilerVersion(),
                                         QSysInfo::buildCpuArchitecture());
}

QString description()
{
    return u"<h3>%1</h3>"
           "版本：%2<br/>"
           "%3<br/>"
           "<br/>"_s.arg(QStringLiteral("终听"), QCoreApplication::applicationVersion(), qtVersion());
}
} // namespace

namespace Fooyin {
AboutDialog::AboutDialog(SettingsManager* settings, QWidget* parent)
    : QDialog{parent}
    , m_icon{new QLabel(this)}
    , m_updateChecker{new UpdateChecker{settings, this}}
{
    setWindowTitle(QStringLiteral("关于终听"));
    auto* layout = new QGridLayout(this);
    layout->setSizeConstraint(QLayout::SetFixedSize);

    auto* aboutLabel = new QLabel(description() + copyright());
    aboutLabel->setWordWrap(true);
    aboutLabel->setOpenExternalLinks(true);
    aboutLabel->setTextInteractionFlags(Qt::TextBrowserInteraction);

    auto* buttonBox          = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton* closeButton = buttonBox->button(QDialogButtonBox::Close);
    buttonBox->addButton(closeButton, QDialogButtonBox::AcceptRole);
    QObject::connect(buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);

    refreshApplicationIcon();

    layout->addWidget(m_icon, 0, 0);
    layout->addWidget(aboutLabel, 0, 1);
    layout->addWidget(buttonBox, 4, 1);
}

void AboutDialog::refreshApplicationIcon()
{
    m_icon->setPixmap(Gui::applicationIcon().pixmap(IconSize));
}
} // namespace Fooyin

#include "moc_aboutdialog.cpp"
