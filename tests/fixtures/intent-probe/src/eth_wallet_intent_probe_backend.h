#pragma once

#include "rep_eth_wallet_intent_probe_source.h"
#include "logos_module_context.h"

#include <QHash>
#include <QPair>
#include <QString>

// Asks intents_module for one intent at a time, as itself, and publishes the outcome.
class EthWalletIntentProbeBackend : public EthWalletIntentProbeSimpleSource,
                                    public LogosModuleContext
{
public:
    void ask(QString intent, QString paramsJson) override;
    void setAnswer(QString intent, bool ok, QString error) override;

    // intents_module's delivery; the generated glue lets no one else call it.
    QString deliver(const QString& dispatch, const QString& intent, const QString& paramsJson,
                    const QString& requester);

protected:
    void onContextReady() override;

private:
    void fetchResult(const QString& handle);

    QString m_handle;
    QString m_receipt;
    QHash<QString, QPair<bool, QString>> m_answers;
};
