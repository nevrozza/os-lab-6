#pragma once
#include "protocol/protocol.h"
#include "tree/tree.h"
#include <csignal>
#include <iosfwd>
#include <sys/types.h>

extern volatile sig_atomic_t interrupted;

struct TempDirectory {
    std::string path;
    TempDirectory();
    ~TempDirectory();
};
struct Node {
    std::string token;
    pid_t pid = -1;
    Millis last_beat = 0, next_config = 0;
    std::int64_t config_serial = 0;
    bool reported = false, configured = true;
};
struct Pending {
    int id;
    Millis deadline;
};
struct ExecInput {
    bool active = false, has_id = false, started = false;
    int id = 0, batch_count = 0;
    std::int64_t serial = 0, expected = 0, seen = 0, acknowledged = 0;
    Millis last_progress = 0;
    Route route;
    std::string batch, error;
};

class Controller {
    TempDirectory directory;
    Mailbox box{directory.path, "c"};
    std::string worker;
    Tree tree;
    std::map<int, Node> nodes;
    std::map<std::int64_t, Pending> pending;
    std::int64_t sequence = 0, probe_serial = 0;
    Millis heartbeat = 0;
    bool probe_answer = false, exiting = false;

    std::string token;
    std::vector<std::string> header;
    bool invalid_line = false;
    ExecInput execution;

    void output(const std::string& message);
    Route route_to(int id) const;
    Route neighbors(int id) const;
    bool live_path(int id) const;
    void reap();
    void receive();
    void receive_heartbeat(std::istream& input, char op);
    void receive_progress(std::istream& input);
    void receive_result(std::istream& input);
    void maintain();
    void pump(long timeout);
    bool probe(int id);
    void drain();
    void configure(int id);
    bool configure_nodes(const std::vector<int>& ids);
    pid_t spawn(const std::string& name);
    bool stop_node(int id);
    void forget(int id, bool predecessor = false);
    void create(int id, std::optional<int> hint);
    void remove(int id);
    void heartbit(Millis interval);
    void ping(int id);

    bool send_data(const std::string& message);
    void begin_exec();
    void flush_batch();
    void accept_number(const std::string& number);
    void finish_exec();
    void command();
    void accept_token();
    void finish_line();
    void feed(const char* data, std::size_t length);
public:
    Controller();
    ~Controller();
    void run();
};
