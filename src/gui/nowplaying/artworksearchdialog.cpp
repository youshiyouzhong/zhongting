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

#include "artworksearchdialog.h"

#include "artwork/artworkdelegate.h"
#include "artwork/artworkfinder.h"
#include "artwork/artworkitem.h"
#include "artwork/artworkmodel.h"
#include "artwork/artworksaveutils.h"
#include "artwork/sources/artworksource.h"
#include "internalguisettings.h"

#include <core/library/musiclibrary.h>
#include <core/network/networkaccessmanager.h>
#include <core/scripting/scriptparser.h>
#include <gui/coverrepository.h>
#include <gui/widgets/expandedtreeview.h>
#include <utils/settings/settingsmanager.h>

#include <QAbstractItemView>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {
// Stopping playback only starts releasing the file, and the page may be writing a sleeve it fetched on
// its own at the same moment, so a write that is refused now usually succeeds a moment later.
constexpr int CoverWriteAttempts        = 15;
constexpr int CoverWriteRetryIntervalMs = 300;
} // namespace

namespace Fooyin::NowPlaying {
ArtworkSearchDialog::ArtworkSearchDialog(const Track& track, std::shared_ptr<NetworkAccessManager> networkManager,
                                         MusicLibrary* library, CoverRepository* coverRepository,
                                         SettingsManager* settings, QWidget* parent)
    : QDialog{parent}
    , m_track{track}
    , m_networkManager{std::move(networkManager)}
    , m_library{library}
    , m_coverRepository{coverRepository}
    , m_settings{settings}
    , m_finder{new ArtworkFinder{m_networkManager, m_settings, this}}
    , m_model{new ArtworkModel{m_settings, this}}
    , m_view{new ExpandedTreeView{this}}
    , m_titleEdit{new QLineEdit{this}}
    , m_artistEdit{new QLineEdit{this}}
    , m_albumEdit{new QLineEdit{this}}
    , m_searchButton{new QPushButton{tr("搜索"), this}}
    , m_applyButton{new QPushButton{tr("应用为封面"), this}}
    , m_saveButton{new QPushButton{tr("另存为…"), this}}
    , m_status{new QLabel{this}}
    , m_searching{false}
    , m_applying{false}
    , m_searched{false}
{
    setWindowTitle(tr("在线搜索封面"));
    resize(860, 640);
    setWindowModality(Qt::WindowModal);

    ScriptParser parser;
    const QString title  = parser.evaluate(m_settings->value<Settings::Gui::Internal::ArtworkTitleField>(), track);
    const QString artist = parser.evaluate(m_settings->value<Settings::Gui::Internal::ArtworkArtistField>(), track);
    const QString album  = parser.evaluate(m_settings->value<Settings::Gui::Internal::ArtworkAlbumField>(), track);

    m_titleEdit->setText(title.isEmpty() ? track.title() : title);
    m_artistEdit->setText(artist.isEmpty() ? track.artist() : artist);
    m_albumEdit->setText(album.isEmpty() ? track.album() : album);

    m_titleEdit->setPlaceholderText(tr("歌曲名"));
    m_artistEdit->setPlaceholderText(tr("歌手"));
    m_albumEdit->setPlaceholderText(tr("专辑（可留空）"));
    m_titleEdit->setClearButtonEnabled(true);
    m_artistEdit->setClearButtonEnabled(true);
    m_albumEdit->setClearButtonEnabled(true);
    m_searchButton->setDefault(true);

    m_view->setModel(m_model);
    m_view->setItemDelegate(new ArtworkDelegate{this});
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setSelectionMode(QAbstractItemView::SingleSelection);
    m_view->setViewMode(ExpandedTreeView::ViewMode::Icon);
    m_view->setUniformRowHeights(false);
    m_view->setHeaderHidden(true);

    m_status->setWordWrap(true);

    auto* fields = new QGridLayout;
    fields->setContentsMargins(0, 0, 0, 0);
    fields->setHorizontalSpacing(8);
    fields->addWidget(new QLabel{tr("歌曲名"), this}, 0, 0);
    fields->addWidget(m_titleEdit, 0, 1);
    fields->addWidget(new QLabel{tr("歌手"), this}, 0, 2);
    fields->addWidget(m_artistEdit, 0, 3);
    fields->addWidget(new QLabel{tr("专辑"), this}, 0, 4);
    fields->addWidget(m_albumEdit, 0, 5);
    fields->addWidget(m_searchButton, 0, 6);
    fields->setColumnStretch(1, 2);
    fields->setColumnStretch(3, 2);
    fields->setColumnStretch(5, 2);

    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(8);
    buttons->addWidget(m_status, 1);
    buttons->addWidget(m_saveButton);
    buttons->addWidget(m_applyButton);
    auto* cancelButton = new QPushButton{tr("取消"), this};
    buttons->addWidget(cancelButton);

    auto* layout = new QVBoxLayout{this};
    layout->setContentsMargins(16, 16, 16, 12);
    layout->setSpacing(10);
    layout->addLayout(fields);
    layout->addWidget(m_view, 1);
    layout->addLayout(buttons);

    QObject::connect(m_searchButton, &QPushButton::clicked, this, &ArtworkSearchDialog::search);
    QObject::connect(m_titleEdit, &QLineEdit::returnPressed, this, &ArtworkSearchDialog::search);
    QObject::connect(m_artistEdit, &QLineEdit::returnPressed, this, &ArtworkSearchDialog::search);
    QObject::connect(m_albumEdit, &QLineEdit::returnPressed, this, &ArtworkSearchDialog::search);
    QObject::connect(m_applyButton, &QPushButton::clicked, this, &ArtworkSearchDialog::applySelected);
    QObject::connect(m_saveButton, &QPushButton::clicked, this, &ArtworkSearchDialog::saveSelected);
    QObject::connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    QObject::connect(m_view, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex&) {
        if(hasSelection() && !m_applying) {
            applySelected();
        }
    });
    QObject::connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this,
                     [this] { updateSelection(); });

    QObject::connect(m_finder, &ArtworkFinder::coverFound, this, [this](const SearchResult& result) {
        m_model->addPendingCover(result);
        updateStatus();
    });
    QObject::connect(m_finder, &ArtworkFinder::coverLoaded, this, [this](const QUrl& url, const ArtworkResult& result) {
        m_model->loadCover(url, result);
        updateSelection();
        updateStatus();
    });
    QObject::connect(m_finder, &ArtworkFinder::coverLoadError, this, [this](const QUrl& url) {
        m_model->removeCover(url);
        updateSelection();
        updateStatus();
    });
    QObject::connect(m_finder, &ArtworkFinder::coverLoadProgress, this,
                     [this](const QUrl& url, int progress) { m_model->updateCoverProgress(url, progress); });
    QObject::connect(m_finder, &ArtworkFinder::searchFinished, this, &ArtworkSearchDialog::searchFinished);

    updateSelection();
    updateStatus();
}

ArtworkSearchDialog::~ArtworkSearchDialog() = default;

void ArtworkSearchDialog::reject()
{
    // The tag write is asynchronous; closing the dialog underneath it would leave the playing page
    // without the cache invalidation that follows a successful write.
    if(m_applying) {
        return;
    }

    QDialog::reject();
}

void ArtworkSearchDialog::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);

    // The page opens the dialog because the user asked for a cover, so the search they would trigger
    // anyway runs once the window is up instead of making them press the button first.
    if(!m_searched
       && (!m_titleEdit->text().trimmed().isEmpty() || !m_artistEdit->text().trimmed().isEmpty()
           || !m_albumEdit->text().trimmed().isEmpty())) {
        search();
    }
}

void ArtworkSearchDialog::search()
{
    if(m_applying) {
        return;
    }

    if(!m_networkManager) {
        m_status->setText(tr("当前没有可用的网络连接，无法在线搜索封面"));
        return;
    }

    const auto sources   = m_finder->sources();
    const bool hasSource = std::ranges::any_of(sources, [](const ArtworkSource* source) {
        return source->enabled() && source->supportedTypes().contains(Track::Cover::Front);
    });
    if(!hasSource) {
        m_status->setText(tr("没有启用可用的封面源，请在「设置 → 界面 → 封面 → 来源」中启用"));
        return;
    }

    const QString title  = m_titleEdit->text().trimmed();
    const QString artist = m_artistEdit->text().trimmed();
    const QString album  = m_albumEdit->text().trimmed();

    if(title.isEmpty() && artist.isEmpty() && album.isEmpty()) {
        m_status->setText(tr("请先填写歌曲名、歌手或专辑"));
        m_titleEdit->setFocus();
        return;
    }

    m_searched  = true;
    m_searching = true;
    m_model->clear();
    m_searchButton->setEnabled(false);
    setCursor(Qt::BusyCursor);
    updateSelection();
    updateStatus();

    m_finder->findArtwork(Track::Cover::Front, artist, album, title);
}

void ArtworkSearchDialog::searchFinished()
{
    m_searching = false;
    unsetCursor();
    m_searchButton->setEnabled(true);
    updateSelection();
    updateStatus();
}

void ArtworkSearchDialog::updateSelection()
{
    const bool canUse = hasSelection() && !m_applying;
    m_applyButton->setEnabled(canUse);
    m_saveButton->setEnabled(canUse);
}

void ArtworkSearchDialog::updateStatus()
{
    if(m_applying) {
        return;
    }

    const int count = m_model->rowCount({});

    if(m_searching) {
        if(count > 0) {
            m_status->setText(tr("已找到 %1 张封面，仍在搜索更多来源…").arg(count));
        }
        else {
            m_status->setText(tr("正在搜索封面…"));
        }
        return;
    }

    if(count == 0) {
        m_status->setText(tr("没有找到封面，试试修改歌曲名、歌手或专辑"));
    }
    else {
        m_status->setText(tr("找到 %1 张封面，选中后点击「应用为封面」").arg(count));
    }
}

ArtworkResult ArtworkSearchDialog::selectedResult() const
{
    if(m_view->selectionModel() == nullptr) {
        return {};
    }

    const QModelIndexList selected = m_view->selectionModel()->selectedIndexes();
    if(selected.empty()) {
        return {};
    }

    return selected.front().data(ArtworkItem::Result).value<ArtworkResult>();
}

bool ArtworkSearchDialog::hasSelection() const
{
    if(m_view->selectionModel() == nullptr) {
        return false;
    }

    const QModelIndexList selected = m_view->selectionModel()->selectedIndexes();
    return !selected.empty() && selected.front().data(ArtworkItem::IsLoaded).toBool();
}

void ArtworkSearchDialog::applySelected()
{
    if(m_applying) {
        return;
    }

    const ArtworkResult result = selectedResult();
    if(result.image.isEmpty() || !m_track.isValid()) {
        return;
    }

    // A single track's cover has to live inside the track: a file in the folder is shared by every song
    // in it, so applying one song's sleeve would silently replace the cover of all its neighbours.
    if(!QFileInfo{m_track.filepath()}.isFile()) {
        m_status->setText(tr("当前曲目没有本地文件，无法写入封面"));
        return;
    }

    if(m_library == nullptr) {
        m_status->setText(tr("当前曲目不在音乐库中，无法写入标签"));
        return;
    }

    const auto saveMethods
        = m_settings->value<Settings::Gui::Internal::ArtworkSaveMethods>().value<ArtworkSaveMethods>();
    const ArtworkSaveOptions options   = saveMethods.value(Track::Cover::Front);
    const ArtworkSaveResult saveResult = prepareArtworkForSave(result, options.format, options.quality);

    m_applying = true;
    updateSelection();
    m_status->setText(tr("正在写入封面…"));

    writeCover(m_track, saveResult.mimeType, saveResult.image, 0);
}

void ArtworkSearchDialog::writeCover(const Track& track, const QString& mimeType, const QByteArray& data, int attempt)
{
    TrackCoverData coverData;
    coverData.tracks = TrackList{track};
    coverData.coverData.emplace(Track::Cover::Front, CoverImage{.mimeType = mimeType, .data = data});

    m_library->writeTrackCovers(coverData).finished.then(
        this, [this, track, mimeType, data, attempt](const WriteResult& writeResult) {
            if(writeResult.succeeded > 0) {
                finishApply();
                return;
            }

            if(attempt + 1 < CoverWriteAttempts) {
                m_status->setText(tr("写入被拒绝，正在重试…"));
                QTimer::singleShot(CoverWriteRetryIntervalMs, this, [this, track, mimeType, data, attempt] {
                    writeCover(track, mimeType, data, attempt + 1);
                });
                return;
            }

            m_applying = false;
            m_status->setText(tr("写入封面失败：%1\n封面未写入，文件可能正在播放、被其它程序占用或没有写权限。")
                                  .arg(QDir::toNativeSeparators(track.filepath())));
            updateSelection();
        });
}

void ArtworkSearchDialog::finishApply()
{
    m_applying = false;

    // The repository broadcasts coverAdded when the cache is cleared, which is what refreshes the
    // playing page and every other cover view. The dialog has nothing left to do after that.
    if(m_coverRepository != nullptr) {
        m_coverRepository->removeFromCache(m_track, *m_settings);
    }

    Q_EMIT coverApplied();
    accept();
}

void ArtworkSearchDialog::saveSelected()
{
    const ArtworkResult result = selectedResult();
    if(result.image.isEmpty()) {
        return;
    }

    const QString title
        = m_track.title().isEmpty()
            ? (m_titleEdit->text().trimmed().isEmpty() ? QStringLiteral("cover") : m_titleEdit->text().trimmed())
            : m_track.title();
    const QString suggested = QStringLiteral("%1.jpg").arg(title);

    const QString path
        = QFileDialog::getSaveFileName(this, tr("保存封面"), suggested, tr("图片 (*.jpg *.jpeg *.png *.webp)"));
    if(path.isEmpty()) {
        return;
    }

    QImage image;
    if(!image.loadFromData(result.image) || !image.save(path)) {
        m_status->setText(tr("保存失败，无法写入所选路径"));
        return;
    }

    m_status->setText(tr("已保存到 %1").arg(QFileInfo{path}.fileName()));
}
} // namespace Fooyin::NowPlaying
