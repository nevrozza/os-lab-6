#include "protocol.h"
#include <charconv>
#include <ctime>
#include <limits>
#include <stdexcept>

bool parse_i64(const std::string& text, std::int64_t& value) {
    if (text.empty()) return false;
    const char* first = text.data();
    const char* last = first + text.size();
    // from_chars принимает минус, но не плюс перед целым числом
    if (*first == '+') {
        ++first;
        if (first == last || *first == '-') return false;
    }
    // Проверяем ошибку преобразования и что разобрана вся строка
    auto result = std::from_chars(first, last, value);
    return result.ec == std::errc{} && result.ptr == last;
}

bool parse_int(const std::string& text, int& value) {
    std::int64_t number;
    if (!parse_i64(text, number) || number < std::numeric_limits<int>::min() ||
        number > std::numeric_limits<int>::max()) return false;
    value = static_cast<int>(number);
    return true;
}

Millis now_ms() {
    timespec ts{};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == -1)
        throw std::runtime_error("clock_gettime failed");
    // Переводим секунды и наносекунды в миллисекунды
    return static_cast<Millis>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

std::string encode_route(const Route& route) {
    std::string result;
    for (const auto& token : route) {
        if (!result.empty()) result += ',';
        result += token;
    }
    return result;
}
Route decode_route(const std::string& text) {
    Route result;
    std::size_t start = 0;
    while (start < text.size()) {
        // Запятая разделяет имена узлов в маршруте
        auto end = text.find(',', start);
        result.push_back(text.substr(start, end - start));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return result;
}
