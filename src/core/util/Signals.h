#pragma once

class QObject;

// SIGINT, SIGTERM and SIGHUP quit the event loop instead of killing the process,
// so shutdown runs: eUICC channels are closed and a Nordic CMUX link returns to
// plain AT. Call once, from the main thread, with an object that lives as long
// as the event loop. On Windows a console control handler does the same for
// Ctrl+C, Ctrl+Break and closing the console window.
void quitOnSignals(QObject *context);
