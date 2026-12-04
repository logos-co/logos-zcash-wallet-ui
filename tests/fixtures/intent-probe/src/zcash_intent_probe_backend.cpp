#include "zcash_intent_probe_backend.h"

#include "logos_sdk.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

namespace {

const QString kIntents = QStringLiteral("intents_module");

QJsonObject parse(const QString& v)
{
    return QJsonDocument::fromJson(v.toUtf8()).object();
}

} // namespace

void ZcashIntentProbeBackend::onContextReady()
{
    modules().bind_intents(kIntents).onSettled([this](const QString& handle) { fetchResult(handle); });
}

void ZcashIntentProbeBackend::ask(QString intent, QString paramsJson)
{
    m_handle.clear();
    m_receipt.clear();
    setOutcome(QStringLiteral("asking"));
    if (!isContextReady()) {
        setOutcome(QStringLiteral("refused: no intents_module"));
        return;
    }
    modules().bind_intents(kIntents).requestAsyncResult(intent, paramsJson,
        [this](logos::AsyncResult<QString> reply) {
            const QJsonObject r = parse(reply.value);
            if (!reply.ok() || !r.value(QStringLiteral("ok")).toBool()) {
                const QString why = r.value(QStringLiteral("error")).toString();
                setOutcome(QStringLiteral("refused: ") + (why.isEmpty() ? QStringLiteral("call failed") : why));
                return;
            }
            m_handle = r.value(QStringLiteral("handle")).toString();
            m_receipt = r.value(QStringLiteral("receipt")).toString();
            setOutcome(QStringLiteral("waiting"));
            fetchResult(m_handle);   // it may have settled before this reply
        },
        Timeout(10000));
}

void ZcashIntentProbeBackend::fetchResult(const QString& handle)
{
    if (!isContextReady() || handle.isEmpty() || handle != m_handle) return;
    modules().bind_intents(kIntents).resultAsyncResult(handle, m_receipt,
        [this, handle](logos::AsyncResult<QString> reply) {
            const QJsonObject r = parse(reply.value);
            if (handle != m_handle || r.value(QStringLiteral("state")).toString() != QStringLiteral("settled")) return;
            const QJsonObject result = r.value(QStringLiteral("result")).toObject();
            setOutcome(result.value(QStringLiteral("ok")).toBool()
                           ? QStringLiteral("ok")
                           : QStringLiteral("error: ") + result.value(QStringLiteral("error")).toString());
        },
        Timeout(10000));
}

void ZcashIntentProbeBackend::answerWith(QString error)
{
    m_answer = error;
}

QString ZcashIntentProbeBackend::deliver(const QString& dispatch, const QString& intent,
                                         const QString& paramsJson, const QString& requester)
{
    const QJsonObject delivered{{QStringLiteral("n"), ++m_delivered},
                                {QStringLiteral("intent"), intent},
                                {QStringLiteral("params"), parse(paramsJson)},
                                {QStringLiteral("requester"), requester}};
    const QString error = m_answer;
    // Answered after this call returns, as a provider does; `hold` leaves it unanswered.
    QTimer::singleShot(0, this, [this, dispatch, delivered, error] {
        setDeliveredJson(QString::fromUtf8(QJsonDocument(delivered).toJson(QJsonDocument::Compact)));
        if (!isContextReady() || error == QLatin1String("hold")) return;
        modules().bind_intents(kIntents).respondAsync(dispatch, error.isEmpty(), QStringLiteral("{}"), error,
                                                      [](QString) {}, Timeout(10000));
    });
    return QStringLiteral("{\"ok\":true}");
}
