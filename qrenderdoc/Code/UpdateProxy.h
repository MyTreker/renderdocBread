#pragma once

#include <QNetworkProxy>
#include <QProcess>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <functional>

namespace UpdateProxy
{
inline bool HasProxy(const QProcessEnvironment &env)
{
  return !env.value(QLatin1String("HTTPS_PROXY")).isEmpty() ||
         !env.value(QLatin1String("https_proxy")).isEmpty() ||
         !env.value(QLatin1String("ALL_PROXY")).isEmpty() ||
         !env.value(QLatin1String("all_proxy")).isEmpty();
}

using QueryFunction = QList<QNetworkProxy> (*)(const QNetworkProxyQuery &);

#if defined(Q_OS_WIN)
inline QString ProxyUrl(const QList<QNetworkProxy> &routes)
{
  for(const QNetworkProxy &proxy : routes)
  {
    // A PAC script may explicitly put DIRECT before another route.
    if(proxy.type() == QNetworkProxy::NoProxy || proxy.type() == QNetworkProxy::DefaultProxy)
      break;
    if(proxy.type() != QNetworkProxy::HttpProxy && proxy.type() != QNetworkProxy::Socks5Proxy)
      continue;

    QUrl url;
    url.setScheme(proxy.type() == QNetworkProxy::HttpProxy ? QLatin1String("http")
                                                           : QLatin1String("socks5h"));
    url.setHost(proxy.hostName());
    if(url.host().isEmpty() || !proxy.port())
      continue;
    url.setPort(proxy.port());
    if(!proxy.user().isEmpty())
    {
      url.setUserName(proxy.user());
      url.setPassword(proxy.password());
    }
    return QString::fromLatin1(url.toEncoded());
  }
  return QString();
}

class SystemLookup : public QThread
{
public:
  SystemLookup(const QUrl &url, QueryFunction query) : m_Url(url), m_Query(query) {}
  QString endpoint;

private:
  void run() override { endpoint = ProxyUrl(m_Query(QNetworkProxyQuery(m_Url))); }
  const QUrl m_Url;
  QueryFunction m_Query;
};
#endif

// Resolve once per request, including fresh settings when the user retries a download.
// Keep curl's environment overrides and NO_PROXY semantics local to the child process.
inline void Resolve(QProcess *process, const QUrl &url, const std::function<void()> &ready,
                    QueryFunction query = QNetworkProxyFactory::systemProxyForQuery)
{
  const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  process->setProcessEnvironment(env);
#if defined(Q_OS_WIN)
  if(!HasProxy(env) && env.value(QLatin1String("NO_PROXY")).trimmed() != QLatin1String("*"))
  {
    // WPAD/PAC discovery can block. Bound the wait and discard late answers on timeout or close.
    SystemLookup *lookup = new SystemLookup(url, query);
    QTimer *deadline = new QTimer(process);
    deadline->setSingleShot(true);
    QObject::connect(deadline, &QTimer::timeout, deadline, [deadline, ready]() {
      deadline->deleteLater();
      ready();
    });
    QObject::connect(lookup, &QThread::finished, deadline, [process, lookup, deadline, ready]() {
      if(!deadline->isActive())
        return;
      deadline->stop();
      deadline->deleteLater();
      if(!lookup->endpoint.isEmpty())
      {
        QProcessEnvironment child = process->processEnvironment();
        child.insert(QLatin1String("HTTPS_PROXY"), lookup->endpoint);
        process->setProcessEnvironment(child);
      }
      ready();
    });
    QObject::connect(lookup, &QThread::finished, lookup, &QObject::deleteLater);
    deadline->start(10000);
    lookup->start();
    return;
  }
#else
  Q_UNUSED(url);
  Q_UNUSED(query);
#endif
  ready();
}
}
