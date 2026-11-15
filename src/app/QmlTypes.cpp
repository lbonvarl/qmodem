#include "QmlTypes.h"

#include <QJSEngine>

namespace {
AppContext *s_app = nullptr;
Theme *s_theme = nullptr;

template <typename T>
T *owned(T *instance)
{
    Q_ASSERT_X(instance, "QmlTypes", "QmlTypes::setInstances() must run before QML loads");
    QJSEngine::setObjectOwnership(instance, QJSEngine::CppOwnership); // main() owns them
    return instance;
}
} // namespace

void QmlTypes::setInstances(AppContext *app, Theme *theme)
{
    s_app = app;
    s_theme = theme;
}

AppContext *AppSingleton::create(QQmlEngine *, QJSEngine *)
{
    return owned(s_app);
}

Theme *ThemeSingleton::create(QQmlEngine *, QJSEngine *)
{
    return owned(s_theme);
}
