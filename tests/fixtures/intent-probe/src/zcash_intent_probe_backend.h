#pragma once

#include "rep_zcash_intent_probe_source.h"
#include "logos_module_context.h"

#include <QString>

// Asks intents_module for one intent at a time, as itself, and publishes the outcome.
class ZcashIntentProbeBackend : public ZcashIntentProbeSimpleSource,
                                   public LogosModuleContext
{
public:
    void ask(QString intent, QString paramsJson) override;
    void answerWith(QString error) override;

    // intents_module's delivery of tor.manage or zcash.node.configure, through the generated glue.
    QString deliver(const QString& dispatch, const QString& intent, const QString& paramsJson,
                    const QString& requester);

protected:
    void onContextReady() override;

private:
    void fetchResult(const QString& handle);

    QString m_handle;
    QString m_receipt;
    QString m_answer;
    int m_delivered = 0;
};
