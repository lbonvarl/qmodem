#pragma once

#include <QString>

// Create a raw PTY pair on Linux or macOS. Both descriptors are non-blocking
// and close-on-exec; the caller owns them and should keep the slave open while
// waiting for clients. On failure both are -1, path is empty and errno is set.
bool openRawPty(int &master, int &slave, QString &path);
