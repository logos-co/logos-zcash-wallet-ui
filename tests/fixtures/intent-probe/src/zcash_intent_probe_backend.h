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

protected:
    void onContextReady() override;

private:
    void fetchResult(const QString& handle);

    QString m_handle;
    QString m_receipt;
};
