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

#pragma once

#include <QWidget>

namespace Fooyin {
/*!
 * Small title bar badge for the update download. Shows a progress ring while downloading and turns
 * into a clickable "install" button once the installer is ready.
 */
class UpdateIndicator : public QWidget
{
    Q_OBJECT

public:
    explicit UpdateIndicator(QWidget* parent = nullptr);

    void setDownloading(int percent);
    void setReady(const QString& version);
    void setFailed(const QString& reason);
    void clear();

Q_SIGNALS:
    void clicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;

private:
    enum class State
    {
        Hidden,
        Downloading,
        Ready,
        Failed
    };

    void updateTooltip();

    State m_state;
    int m_percent;
    QString m_version;
    QString m_reason;
};
} // namespace Fooyin
