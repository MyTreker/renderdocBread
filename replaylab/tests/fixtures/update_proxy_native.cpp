#include <QCoreApplication>
#include <QTextStream>
#include "Code/UpdateProxy.h"

static QList<QNetworkProxy> Routes(const QNetworkProxyQuery &query)
{
  if(query.url().host() == QLatin1String("cancel.invalid"))
  {
    // Flush the event queue after the worker finishes, including any stale callbacks.
    auto app = QCoreApplication::instance();
    QObject::connect(QThread::currentThread(), &QThread::finished, app,
                     [app]() { QTimer::singleShot(0, app, &QCoreApplication::quit); });
  }
  if(query.url().host() != QLatin1String("update.invalid") ||
     query.url().scheme() != QLatin1String("https") ||
     QThread::currentThread() == QCoreApplication::instance()->thread())
    return {QNetworkProxy(QNetworkProxy::NoProxy)};
  const int port = QCoreApplication::arguments()[1].toInt();
  return {QNetworkProxy(QNetworkProxy::HttpProxy, QStringLiteral("127.0.0.1"), port)};
}

int main(int argc, char **argv)
{
  QCoreApplication app(argc, argv);
  const QStringList args = app.arguments();
  if(args.size() != 3)
    return 1;

  QNetworkProxy socks(QNetworkProxy::Socks5Proxy, QStringLiteral("::1"), 1080);
  if(UpdateProxy::ProxyUrl({socks}) != QLatin1String("socks5h://[::1]:1080") ||
     !UpdateProxy::ProxyUrl({QNetworkProxy(QNetworkProxy::NoProxy), socks}).isEmpty())
    return 3;

  QProcess process;
  const auto before = QProcessEnvironment::systemEnvironment();
  auto stale = before;
  stale.insert(QLatin1String("HTTPS_PROXY"), QLatin1String("http://stale.invalid:80"));
  process.setProcessEnvironment(stale);
  QTimer::singleShot(0, &app, [&]() {
    if(args[1] == QLatin1String("cancel"))
    {
      QProcess pending;
      UpdateProxy::Resolve(
          &pending, QUrl(args[2]), []() { QCoreApplication::exit(5); }, Routes);
      return;
    }
    UpdateProxy::Resolve(
        &process, QUrl(args[2]),
        [&]() {
          const auto child = process.processEnvironment();
          QTextStream(stdout) << child.value(QLatin1String("HTTPS_PROXY")) << '\n'
                              << child.value(QLatin1String("ALL_PROXY")) << '\n'
                              << child.value(QLatin1String("NO_PROXY")) << '\n'
                              << int(UpdateProxy::HasProxy(child)) << '\n';
          app.exit(before == QProcessEnvironment::systemEnvironment() ? 0 : 4);
        },
        Routes);
  });
  return app.exec();
}
