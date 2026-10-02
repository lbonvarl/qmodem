#pragma once

#include <QHash>
#include <QString>
#include <QVariant>

// Reader for the TOML subset Omarchy theme files use: [table] / [a.b] headers,
// key = "basic string" | 'literal string' | integer | float | boolean |
// single-line arrays of those. Inline tables and multi-line strings are not
// supported; unparsable lines are skipped rather than failing the whole file.
namespace TomlLite {

// Flat map: "section.key" -> value ("key" for keys before any header).
using Table = QHash<QString, QVariant>;

Table parse(const QString &text);
Table parseFile(const QString &path, bool *ok = nullptr);

} // namespace TomlLite
