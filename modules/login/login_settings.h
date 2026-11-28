#pragma once

#include "scada/session_service.h"

#include <memory>

class SettingsStore;

// The settings store the login keeps its user list and server addresses in:
// the --test-settings-file one in an E2E run, otherwise the registry (Windows)
// or the per-user settings file. The Connections list lives there too
// (docs/product/qt-client-multi-server.md, decision B).
std::shared_ptr<SettingsStore> CreateUserSettingsStore();

// The security a connection besides the login's signs in with in `mode`: the
// client's own application instance certificate (made on first use, as the
// login makes it) and its trust list, as the login uses them; nothing for
// None.
scada::SessionSecuritySettings MakeClientSecuritySettings(
    scada::SessionSecuritySettings::Mode mode);
