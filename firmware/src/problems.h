#pragma once
// What went wrong, in words: a short title for the corner of the screen and one line of advice.
#include <cstring>
#include <string>
#include "exchanges.h"

struct Problem { const char *title, *hint; };
static Problem problemFor(const std::string &s) {
    auto starts = [&](const char *p) { return !s.compare(0, strlen(p), p); };
    if (s == "No Wi-Fi") return {"Немає Wi-Fi", "Перевір назву й пароль"};
    if (s == "Syncing clock") return {"Час", "Потрібен доступ до інтернету"};
    if (s == "Connecting Wi-Fi") return {"Wi-Fi", "Підключаюся до мережі"};
    if (starts("HTTPS 401")) return {"Ключ", "Перевір ключ, його права та обмеження за IP"};
    if (starts("HTTPS 403")) return {"Відмова", "Перевір права ключа, IP або доступність біржі у твоїй країні"};
    if (starts("HTTPS 429")) return {"Ліміт", "Забагато запитів. Девайс повторить за хвилину"};
    if (starts("HTTPS 451")) return {"Регіон", "Біржа недоступна у твоїй країні"};
    if (starts("HTTPS 5")) return {"Біржа", "Збій на боці біржі, девайс повторить сам"};
    if (starts("HTTPS -") || s == "HTTPS setup error") return {"Зв’язок", "Перевір Wi-Fi та інтернет"};
    if (starts("HTTPS")) return {"Помилка", "Неочікувана відповідь, девайс повторить"};
    for (unsigned i = 0; i < EX_COUNT; ++i)  // "Bybit 10003": the exchange answered with an error code
        if (starts((std::string(EX_NAMES[i]) + " ").c_str())) return {"Відхилено", "Перевір права, термін дії та IP ключа"};
    if (s == "Missing PnL") return {"Без PnL", "Біржа не передала PnL позиції"};
    if (s == "Response too large") return {"Обсяг", "Відповідь біржі завелика"};
    if (s == "Signing error") return {"Підпис", "Перевір, чи правильно введено секрет"};
    return {"Дані", "Незрозуміла відповідь, девайс повторить"};
}
