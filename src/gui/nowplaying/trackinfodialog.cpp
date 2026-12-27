/*
 * Fooyin
 * Copyright © 2026, zhongting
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

#include "trackinfodialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

namespace {
// Multiple artists and genres are shown on one line. The separator keeps spaces around the slash, so a
// name that legitimately carries a slash, such as AC/DC, is not taken apart.
const auto ValueSeparator = QStringLiteral(" / ");

QString joinValues(const QStringList& values)
{
    return values.join(ValueSeparator);
}

QStringList splitValues(const QString& text)
{
    static const QRegularExpression separator{QStringLiteral(R"(\s+/\s+|\s*;\s*|\s*；\s*)")};

    QStringList values;
    for(const QString& part : text.split(separator, Qt::SkipEmptyParts)) {
        const QString trimmed = part.trimmed();
        if(!trimmed.isEmpty()) {
            values.push_back(trimmed);
        }
    }
    return values;
}

// Windows is the strictest of the three platforms and the one this page is used on most, so its rules
// are applied everywhere: a name saved here must stay a legal name if the file is later synced.
QString sanitiseFileName(QString name)
{
    static const QString invalid = QStringLiteral("<>:\"/\\|?*");

    for(qsizetype index{0}; index < name.size(); ++index) {
        const QChar character = name.at(index);
        if(character.unicode() < 0x20 || invalid.contains(character)) {
            name[index] = u'_';
        }
    }

    name = name.simplified();
    while(name.endsWith(u' ') || name.endsWith(u'.')) {
        name.chop(1);
    }
    return name;
}

QString suggestedName(const Fooyin::Track& track)
{
    QStringList parts;

    const QString artist = track.primaryArtist().trimmed();
    if(!artist.isEmpty()) {
        parts.push_back(artist);
    }

    QString title = track.title().trimmed();
    if(title.isEmpty()) {
        title = QFileInfo{track.filepath()}.completeBaseName();
    }
    if(!title.isEmpty()) {
        parts.push_back(title);
    }

    QString name = sanitiseFileName(parts.join(QStringLiteral(" - ")));
    if(name.isEmpty()) {
        name = QFileInfo{track.filepath()}.completeBaseName();
    }
    return name;
}
} // namespace

namespace Fooyin::NowPlaying {
TrackInfoDialog::TrackInfoDialog(const Track& track, QWidget* parent)
    : QDialog{parent}
    , m_track{track}
    , m_title{new QLineEdit{track.title(), this}}
    , m_artists{new QLineEdit{joinValues(track.artists()), this}}
    , m_album{new QLineEdit{track.album(), this}}
    , m_albumArtists{new QLineEdit{joinValues(track.albumArtists()), this}}
    , m_year{new QLineEdit{track.year() > 0 ? QString::number(track.year()) : QString{}, this}}
    , m_trackNumber{new QLineEdit{track.trackNumber(), this}}
    , m_discNumber{new QLineEdit{track.discNumber(), this}}
    , m_genres{new QLineEdit{joinValues(track.genres()), this}}
    , m_comment{new QLineEdit{track.comment(), this}}
    , m_rename{new QCheckBox{tr("保存时同时重命名文件"), this}}
    , m_fileName{new QLineEdit{this}}
    , m_namePreview{new QLabel{this}}
    , m_nameEdited{false}
    , m_suggestedName{suggestedName(track)}
{
    setWindowTitle(tr("编辑歌曲信息"));
    setMinimumWidth(480);

    const QString extension = QFileInfo{track.filepath()}.suffix();

    m_title->setPlaceholderText(tr("留空则显示文件名"));
    m_artists->setPlaceholderText(tr("多个歌手用 / 或 ; 分隔"));
    m_genres->setPlaceholderText(tr("多个流派用 / 或 ; 分隔"));
    m_year->setPlaceholderText(tr("例如 2004"));
    m_trackNumber->setPlaceholderText(tr("例如 3 或 3/12"));

    auto* tagsHeading = new QLabel{tr("标签"), this};
    QFont headingFont{tagsHeading->font()};
    headingFont.setWeight(QFont::DemiBold);
    tagsHeading->setFont(headingFont);

    auto* form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(8);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->addRow(tr("标题"), m_title);
    form->addRow(tr("艺术家"), m_artists);
    form->addRow(tr("专辑"), m_album);
    form->addRow(tr("专辑艺术家"), m_albumArtists);
    form->addRow(tr("年份"), m_year);
    form->addRow(tr("音轨号"), m_trackNumber);
    form->addRow(tr("光盘号"), m_discNumber);
    form->addRow(tr("流派"), m_genres);
    form->addRow(tr("注释"), m_comment);

    auto* rule = new QFrame{this};
    rule->setFrameShape(QFrame::HLine);
    rule->setFrameShadow(QFrame::Sunken);

    auto* nameHeading = new QLabel{tr("文件名"), this};
    nameHeading->setFont(headingFont);

    m_rename->setChecked(false);

    const bool hasLocalFile = !track.filepath().isEmpty() && !track.isRemoteFile() && !track.isInArchive();
    m_rename->setEnabled(hasLocalFile);
    if(!hasLocalFile) {
        m_rename->setText(tr("远程曲目或压缩包内的曲目不支持重命名"));
        m_rename->setToolTip(tr("曲目的音频文件在服务器上或打包在压缩包里，无法在本地改名。"));
    }

    auto* nameRow = new QHBoxLayout;
    nameRow->setContentsMargins(0, 0, 0, 0);
    nameRow->setSpacing(8);
    nameRow->addWidget(m_fileName, 1);
    if(!extension.isEmpty()) {
        auto* suffix = new QLabel{QStringLiteral(".%1").arg(extension), this};
        nameRow->addWidget(suffix);
    }

    m_namePreview->setObjectName(QStringLiteral("fileNamePreview"));
    m_namePreview->setWordWrap(true);

    auto* nameBox = new QVBoxLayout;
    nameBox->setContentsMargins(18, 0, 0, 0);
    nameBox->setSpacing(6);
    nameBox->addLayout(nameRow);
    nameBox->addWidget(m_namePreview);

    auto* buttons    = new QDialogButtonBox{this};
    auto* saveButton = buttons->addButton(tr("保存"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    saveButton->setDefault(true);

    auto* layout = new QVBoxLayout{this};
    layout->setContentsMargins(20, 18, 20, 14);
    layout->setSpacing(10);
    layout->addWidget(tagsHeading);
    layout->addLayout(form);
    layout->addSpacing(4);
    layout->addWidget(rule);
    layout->addWidget(nameHeading);
    layout->addWidget(m_rename);
    layout->addLayout(nameBox);
    layout->addSpacing(6);
    layout->addWidget(buttons);

    m_fileName->setText(m_suggestedName);
    refreshNameSuggestion();
    updateStates();

    // The name follows the tags until it is typed over, which is the common case: a corrected title
    // should reach the filename without a second edit.
    const auto followTags = [this] {
        if(!m_nameEdited) {
            m_fileName->setText(suggestedName(editedTrack()));
            refreshNameSuggestion();
        }
    };
    QObject::connect(m_title, &QLineEdit::textChanged, this, followTags);
    QObject::connect(m_artists, &QLineEdit::textChanged, this, followTags);
    QObject::connect(m_fileName, &QLineEdit::textEdited, this, [this] {
        m_nameEdited = true;
        refreshNameSuggestion();
    });
    QObject::connect(m_rename, &QCheckBox::toggled, this, [this] {
        updateStates();
        refreshNameSuggestion();
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, this, &TrackInfoDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, this, &TrackInfoDialog::reject);
}

Track TrackInfoDialog::editedTrack() const
{
    Track edited{m_track};

    edited.setTitle(m_title->text().trimmed());
    edited.setArtists(splitValues(m_artists->text()));
    edited.setAlbum(m_album->text().trimmed());
    edited.setAlbumArtists(splitValues(m_albumArtists->text()));

    const QString yearText = m_year->text().trimmed();
    if(yearText.isEmpty()) {
        edited.setDate({});
    }
    else {
        const int year = yearText.toInt();
        if(year <= 0) {
            edited.setDate({});
        }
        else {
            // The tag writer stores Date, so the year has to reach the date string as well. Keep the
            // month and day of an existing full date rather than dropping them.
            const QString currentDate = edited.date();
            QString date              = QString::number(year);
            if(currentDate.size() > 4 && currentDate.left(4).toInt() == edited.year()) {
                date += currentDate.mid(4);
            }
            edited.setDate(date);
        }
    }

    edited.setTrackNumber(m_trackNumber->text().trimmed());
    edited.setDiscNumber(m_discNumber->text().trimmed());
    edited.setGenres(splitValues(m_genres->text()));
    edited.setComment(m_comment->text().trimmed());

    return edited;
}

bool TrackInfoDialog::renameFile() const
{
    return m_rename->isEnabled() && m_rename->isChecked() && !newFileName().isEmpty();
}

QString TrackInfoDialog::newFileName() const
{
    return sanitiseFileName(m_fileName->text());
}

void TrackInfoDialog::accept()
{
    const bool hasLocalFile = !m_track.filepath().isEmpty() && !m_track.isRemoteFile() && !m_track.isInArchive();

    // Only a local file can be renamed, and a remote track's tags live on its server, so the switch is
    // kept out of reach rather than shown and refused later.
    m_rename->setEnabled(hasLocalFile);

    const QString yearText = m_year->text().trimmed();
    if(!yearText.isEmpty()) {
        bool ok{false};
        const int year = yearText.toInt(&ok);
        if(!ok || year <= 0 || year > 9999) {
            QMessageBox::warning(this, windowTitle(), tr("年份请输入有效的数字，例如 2004。"));
            m_year->setFocus();
            return;
        }
    }

    if(m_rename->isEnabled() && m_rename->isChecked()) {
        const QString name = newFileName();

        if(name.isEmpty()) {
            QMessageBox::warning(this, windowTitle(), tr("文件名不能为空。"));
            m_fileName->setFocus();
            return;
        }

        if(name.size() > 200) {
            QMessageBox::warning(this, windowTitle(), tr("文件名过长，请缩短到 200 个字符以内。"));
            m_fileName->setFocus();
            return;
        }

        if(name != m_fileName->text().trimmed()) {
            m_fileName->setText(name);
        }
    }

    QDialog::accept();
}

void TrackInfoDialog::refreshNameSuggestion()
{
    if(!m_rename->isChecked()) {
        m_namePreview->setText(tr("不修改文件名，仅写入标签。"));
        return;
    }

    const QString extension   = QFileInfo{m_track.filepath()}.suffix();
    const QString directory   = QFileInfo{m_track.filepath()}.absolutePath();
    const QString name        = newFileName();
    const QString fileNameExt = extension.isEmpty() ? name : QStringLiteral("%1.%2").arg(name, extension);
    const QString fullPath    = QDir{directory}.filePath(fileNameExt);

    m_namePreview->setText(tr("将保存为：%1").arg(fullPath));
}

void TrackInfoDialog::updateStates()
{
    const bool renaming = m_rename->isChecked();

    m_fileName->setEnabled(renaming);

    if(!renaming) {
        m_namePreview->setText(tr("不修改文件名，仅写入标签。"));
    }
}
} // namespace Fooyin::NowPlaying
