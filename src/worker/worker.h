#pragma once
#include "protocol/protocol.h"

struct Task {
    std::int64_t serial = 0, expected = 0, received = 0;
    // Расширение GCC/Clang: 128 бит хватает для суммы 10^8 чисел типа int64_t.
    __int128 sum = 0;
    Route reply;
    bool valid = false;
};

void run_worker(Mailbox& box, const std::string& token);
void handle_data(Mailbox& box, Task& task, const Packet& packet);
void report_relay_failure(Mailbox& box, const Packet& packet);
