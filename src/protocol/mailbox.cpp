#include "protocol.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace {
constexpr int queue_limit = 128; // Выбрали максимум сообщений в очереди одного соединения
void require_zmq(int result, const char* operation);
void option(void* socket, int key, int value);
void close_socket(void* socket);
void close_context(void* context);
}

std::string Mailbox::endpoint(const std::string& token, Channel channel) const {
    std::string result = "ipc://" + directory + "/" + token;
    if (channel == Channel::Data) result += "-d"; // Отдельный адрес канала данных
    return result;
}
void* Mailbox::make_inbox(Channel channel) {
    void* sock = zmq_socket(context, ZMQ_PULL);
    if (!sock) throw std::runtime_error("zmq_socket(PULL) failed");
    try {
        // LINGER=0 - не ждём отправки оставшихся сообщений при закрытии
        option(sock, ZMQ_LINGER, 0);
        // RCVHWM - предел очереди входящих сообщений
        option(sock, ZMQ_RCVHWM, queue_limit);
        require_zmq(zmq_bind(sock, endpoint(identity, channel).c_str()), "zmq_bind");
        return sock;
    } catch (...) {
        close_socket(sock);
        throw;
    }
}
Mailbox::Mailbox(std::string directory_, const std::string& token)
    : directory(std::move(directory_)), identity(token) {
    context = zmq_ctx_new();
    if (!context) throw std::runtime_error("zmq_ctx_new failed");
    try {
        control = make_inbox(Channel::Control);
        // Данные получают только worker; c - идентификатор controller.
        if (identity != "c") data = make_inbox(Channel::Data);
    } catch (...) {
        close_socket(control);
        close_socket(data);
        close_context(context);
        throw;
    }
}
Mailbox::~Mailbox() {
    for (const auto* outgoing : {&control_out, &data_out}) {
        for (const auto& entry : *outgoing) close_socket(entry.second);
    }
    close_socket(control);
    close_socket(data);
    close_context(context);
}
void* Mailbox::sender(const std::string& token, Channel channel) {
    auto& outgoing = channel == Channel::Control ? control_out : data_out;
    auto it = outgoing.find(token);
    if (it != outgoing.end()) return it->second;
    void* sock = zmq_socket(context, ZMQ_PUSH);
    if (!sock) throw std::runtime_error("zmq_socket(PUSH) failed");
    try {
        option(sock, ZMQ_LINGER, 0);
        // IMMEDIATE=0 - разрешаем ставить сообщения в очередь ещё до соединения.
        // Успех отправки означает постановку в очередь, а не доставку.
        option(sock, ZMQ_IMMEDIATE, 0);
        // SNDHWM - предел очереди исходящих сообщений
        option(sock, ZMQ_SNDHWM, queue_limit);
        require_zmq(zmq_connect(sock, endpoint(token, channel).c_str()), "zmq_connect");
        outgoing.emplace(token, sock);
    } catch (...) {
        close_socket(sock);
        throw;
    }
    return sock;
}
bool Mailbox::send_frame(const Route& path, const Route& back, const std::string& body,
                         Channel channel) {
    if (path.empty()) return false;
    // Первый узел - ближайший получатель, остальные составляют оставшийся маршрут
    Route rest(path.begin() + 1, path.end());
    const std::string frame = encode_route(rest) + '\n' + encode_route(back) + '\n' + body;
    void* sock = sender(path.front(), channel);
    int result;
    // DONTWAIT - не ждём освобождения очереди; EAGAIN означает, что пока не отправили
    do { result = zmq_send(sock, frame.data(), frame.size(), ZMQ_DONTWAIT); }
    while (result == -1 && zmq_errno() == EINTR);
    if (result >= 0) return true;
    if (zmq_errno() != EAGAIN) require_zmq(result, "zmq_send");
    return false;
}
bool Mailbox::send(const Route& path, const std::string& body, Channel channel) {
    return send_frame(path, Route{identity}, body, channel);
}
bool Mailbox::forward(const Packet& packet, Channel channel) {
    Route back = packet.back;
    back.insert(back.begin(), identity);
    return send_frame(packet.remaining, back, packet.body, channel);
}
std::optional<Packet> Mailbox::receive(Channel channel) {
    zmq_msg_t message;
    require_zmq(zmq_msg_init(&message), "zmq_msg_init");
    const int result = zmq_msg_recv(&message, socket(channel), ZMQ_DONTWAIT);
    if (result == -1) {
        const int error = zmq_errno();
        require_zmq(zmq_msg_close(&message), "zmq_msg_close");
        if (error == EAGAIN || error == EINTR) return std::nullopt;
        throw std::runtime_error(std::string("zmq_msg_recv: ") + zmq_strerror(error));
    }
    std::string frame;
    try {
        frame.assign(static_cast<const char*>(zmq_msg_data(&message)), zmq_msg_size(&message));
    } catch (...) {
        if (zmq_msg_close(&message) == -1) std::fprintf(stderr, "zmq_msg_close failed\n");
        throw;
    }
    require_zmq(zmq_msg_close(&message), "zmq_msg_close");
    // Два перевода строки отделяют прямой маршрут, обратный маршрут и тело сообщения
    auto first = frame.find('\n');
    if (first == std::string::npos) return std::nullopt;
    auto second = frame.find('\n', first + 1);
    if (second == std::string::npos) return std::nullopt;
    return Packet{decode_route(frame.substr(0, first)),
                  decode_route(frame.substr(first + 1, second - first - 1)),
                  frame.substr(second + 1)};
}
void Mailbox::drop(const std::string& token) {
    for (auto* outgoing : {&control_out, &data_out}) {
        auto it = outgoing->find(token);
        if (it != outgoing->end()) {
            close_socket(it->second);
            outgoing->erase(it);
        }
    }
}
void Mailbox::retain(const Route& neighbors) {
    for (auto* outgoing : {&control_out, &data_out}) {
        for (auto it = outgoing->begin(); it != outgoing->end();) {
            if (std::find(neighbors.begin(), neighbors.end(), it->first) == neighbors.end()) {
                close_socket(it->second);
                it = outgoing->erase(it);
            } else ++it;
        }
    }
}

namespace {
void require_zmq(int result, const char* operation) {
    if (result == -1)
        throw std::runtime_error(std::string(operation) + ": " + zmq_strerror(zmq_errno()));
}
void option(void* socket, int key, int value) {
    require_zmq(zmq_setsockopt(socket, key, &value, sizeof(value)), "zmq_setsockopt");
}
void close_socket(void* socket) {
    if (socket && zmq_close(socket) == -1)
        std::fprintf(stderr, "zmq_close: %s\n", zmq_strerror(zmq_errno()));
}
void close_context(void* context) {
    if (!context) return;
    int result;
    do { result = zmq_ctx_term(context); } while (result == -1 && zmq_errno() == EINTR);
    if (result == -1) std::fprintf(stderr, "zmq_ctx_term: %s\n", zmq_strerror(zmq_errno()));
}
}
