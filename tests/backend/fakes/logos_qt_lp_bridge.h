#pragma once

// Stands in for the SDK's logos_qt_lp_bridge.h: the backend's by-name calls (tor_use and the
// chain-source setters) reach the fake zcash_wallet_backend of logos_sdk.h.

#include <QVariant>
#include <nlohmann/json.hpp>

#include "logos_sdk.h"

namespace logos::qt {
inline nlohmann::json toWire(const QVariant &v) {
    switch (v.typeId()) {
    case QMetaType::Bool: return v.toBool();
    case QMetaType::Int:
    case QMetaType::LongLong: return v.toLongLong();
    default: return v.toString().toStdString();
    }
}
struct LpBridge {
    FakeWalletBackend *backend = nullptr;
    static LpBridge *forTarget(FakeWalletBackend *api, const QString &) {
        static LpBridge b;
        b.backend = api;
        return &b;
    }
};
inline nlohmann::json invoke(LpBridge *bridge, const char *method, const nlohmann::json &args, logos::CallError *err, int) {
    const QString m = QString::fromLatin1(method);
    QVariantList a;
    for (const auto &v : args) a << (v.is_string() ? QVariant(QString::fromStdString(v.get<std::string>()))
                                     : v.is_boolean() ? QVariant(v.get<bool>()) : QVariant(qlonglong(v.get<long long>())));
    if (bridge->backend->unknown.contains(m)) {
        bridge->backend->calls.push_back({m, a});
        return nlohmann::json{{"code", "unknown_method"}};
    }
    const QString r = bridge->backend->call(m, a);
    if (r.isEmpty()) {
        if (err) *err = {"timeout", "no reply", "zcash_wallet_backend"};
        return nullptr;
    }
    return r.toStdString();
}
}  // namespace logos::qt
