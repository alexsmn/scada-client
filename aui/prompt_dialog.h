#pragma once

#include "base/awaitable.h"

#include <optional>
#include <string>

class DialogService;

// Asks for one line of text; resolves to it when accepted.
Awaitable<std::u16string> RunPromptDialog(
    DialogService& dialog_service,
    const std::u16string& prompt,
    const std::u16string& title,
    const std::u16string& initial_value = {});

// Asks for a password, its characters hidden as they are typed; nullopt when
// the dialog is cancelled, which an empty password is not.
Awaitable<std::optional<std::u16string>> RunPasswordDialog(
    DialogService& dialog_service,
    std::u16string prompt,
    std::u16string title);
