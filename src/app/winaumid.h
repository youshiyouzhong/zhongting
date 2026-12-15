#pragma once

class QString;

/*!
 * Gives the process a stable identity for the Windows shell: an AppUserModelID, a friendly name
 * registered for it, and the Start menu entry the shell needs in order to resolve that ID.
 */
void registerWindowsApplicationIdentity(const QString& executablePath);
