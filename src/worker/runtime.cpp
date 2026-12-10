#include "worker.h"
#include <algorithm>
#include <cerrno>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
struct Control {
    Millis interval = 0, next_beat = 0;
    std::int64_t serial = 0;
    Route heartbeat_route, neighbors;
};

void handle_control(Mailbox& box, Control& state, const std::string& token,
                    const Packet& packet);
void tick(Mailbox& box, Control& state, const std::string& token);
void receive_control(Mailbox& box, Control& state, const std::string& token);
void receive_data(Mailbox& box, Control& state, Task& task, const std::string& token);
bool is_neighbor(const Control& state, const std::string& token);
}

void run_worker(Mailbox& box, const std::string& token) {
    Control state;
    Task task;
    while (true) {
        tick(box, state, token);
        long timeout = POLL_INTERVAL;
        if (state.interval > 0) {
            timeout = static_cast<long>(std::max<Millis>(0, std::min<Millis>(POLL_INTERVAL, state.next_beat - now_ms())));
        }
        // Два сокета ZeroMQ, обычный fd не нужен; ждём готовности к чтению
        zmq_pollitem_t items[] = {
            {box.socket(), 0, ZMQ_POLLIN, 0},
            {box.socket(Channel::Data), 0, ZMQ_POLLIN, 0}
        };
        if (zmq_poll(items, 2, timeout) == -1) {
            if (zmq_errno() == EINTR) continue;
            throw std::runtime_error("worker zmq_poll failed");
        }
        receive_control(box, state, token);
        tick(box, state, token);
        receive_data(box, state, task, token);
    }
}

namespace {
void receive_control(Mailbox& box, Control& state, const std::string& token) {
    // За проход читаем до 32 управляющих сообщений, чтобы не задерживать другие задачи.
    for (int i = 0; i < 32; ++i) {
        auto packet = box.receive();
        if (!packet) break;
        if (packet->remaining.empty()) {
            handle_control(box, state, token, *packet);
        } else {
            char op = '\0';
            if (!packet->body.empty()) op = packet->body.front();
            // Настройка и ping могут пройти по новым рёбрам, а старые ответы отбрасываем.
            if ((op == 'H' || op == 'R' || op == 'G') &&
                !is_neighbor(state, packet->remaining.front())) continue;
            if (!box.forward(*packet, Channel::Control) && op != 'H' && op != 'G')
                std::cerr << "worker: control relay queue full\n";
        }
    }
}

void receive_data(Mailbox& box, Control& state, Task& task, const std::string& token) {
    // За проход читаем до 8 пакетов данных, чтобы регулярно обрабатывать управление
    for (int i = 0; i < 8; ++i) {
        auto packet = box.receive(Channel::Data);
        if (!packet) break;
        if (packet->remaining.empty()) {
            handle_data(box, task, *packet);
        } else if (!is_neighbor(state, packet->remaining.front()) ||
                   !box.forward(*packet, Channel::Data)) {
            report_relay_failure(box, *packet);
        }
        tick(box, state, token);
    }
}

void handle_control(Mailbox& box, Control& state, const std::string& token,
                    const Packet& packet) {
    std::istringstream input(packet.body);
    input.exceptions(std::ios::badbit);
    char op;
    if (!(input >> op)) return;
    if (op == 'P') {
        std::int64_t serial;
        if (input >> serial) {
            if (!box.send(packet.back, "A " + std::to_string(serial)))
                std::cerr << "worker: probe acknowledgement queue full\n";
        }
    } else if (op == 'C') {
        std::int64_t serial;
        Millis interval;
        std::string neighbors;
        if (!(input >> serial >> interval >> neighbors) || serial < state.serial)
            return;
        if (serial > state.serial) {
            state.serial = serial;
            state.interval = interval;
            state.heartbeat_route = packet.back;
            state.neighbors = decode_route(neighbors);
            box.retain(state.neighbors);
            state.next_beat = now_ms();
        }
        // Повтор C подтверждаем без сброса времени heartbeat.
        if (!box.send(state.heartbeat_route, "K " + std::to_string(serial) + " " + token))
            std::cerr << "worker: configuration acknowledgement queue full\n";
    }
}
void tick(Mailbox& box, Control& state, const std::string& token) {
    const auto time = now_ms();
    if (state.interval <= 0 || time < state.next_beat) return;
    // Heartbeat не блокирует worker; controller обнаруживает потерю по четырём интервалам.
    box.send(state.heartbeat_route, "H " + std::to_string(state.serial) +
             " " + token + " " + std::to_string(time));
    state.next_beat = time + state.interval;
}
bool is_neighbor(const Control& state, const std::string& token) {
    return std::find(state.neighbors.begin(), state.neighbors.end(), token)
           != state.neighbors.end();
}
}
