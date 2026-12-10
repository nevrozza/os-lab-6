#pragma once
#include <map>
#include <optional>
#include <string>
#include <vector>
#include <cstdint>
#include <zmq.h>

using Millis = std::int64_t;
using Route = std::vector<std::string>;
enum class Channel { Control, Data };

constexpr long POLL_INTERVAL = 20; // мс, максимальное ожидание событий за один проход
constexpr long DATA_POLL_INTERVAL = 10; // мс, ожидание освобождения очереди данных
constexpr Millis HEARTBIT_MISSES = 4; // число пропущенных интервалов по заданию
constexpr Millis PROBE_TIMEOUT = 5000; // 5 секунд на ping и настройку
constexpr Millis IDLE_TIMEOUT = 30000; // 30 секунд без прогресса вычисления
constexpr int BATCH_SIZE = 4096; // чисел в одной порции
constexpr int WINDOW_BATCHES = 16; // максимум неподтверждённых порций
constexpr std::int64_t MAX_NUMBERS = 100000000; // максимум чисел в exec

// Сообщения протокола:
// P - ping, A - ответ на ping; C - настройка, K - подтверждение настройки.
// H - heartbeat; B - начало вычисления, D - порция чисел, E - конец ввода.
// G - подтверждение полученных чисел, R - результат или ошибка, X - отмена.

Millis now_ms();
bool parse_int(const std::string& text, int& value);
bool parse_i64(const std::string& text, std::int64_t& value);
std::string encode_route(const Route& route);
Route decode_route(const std::string& text);

struct Packet {
    Route remaining, back;
    std::string body;
};

// Два независимых канала PUSH/PULL в одном контексте ZeroMQ.
// Отправка без блокировки; HWM ограничивает очередь каждого сокета.
class Mailbox {
    std::string directory, identity;
    void* context = nullptr;
    void* control = nullptr;
    void* data = nullptr;
    std::map<std::string, void*> control_out, data_out;
    std::string endpoint(const std::string& token, Channel channel) const;
    void* make_inbox(Channel channel);
    void* sender(const std::string& token, Channel channel);
    bool send_frame(const Route& path, const Route& back, const std::string& body,
                    Channel channel);
public:
    Mailbox(std::string directory, const std::string& token);
    ~Mailbox();
    Mailbox(const Mailbox&) = delete;
    Mailbox& operator=(const Mailbox&) = delete;
    void* socket(Channel channel = Channel::Control) const {
        if (channel == Channel::Control) return control;
        return data;
    }
    bool send(const Route& path, const std::string& body, Channel channel = Channel::Control);
    bool forward(const Packet& packet, Channel channel);
    std::optional<Packet> receive(Channel channel = Channel::Control);
    void drop(const std::string& token);
    void retain(const Route& neighbors);
};
