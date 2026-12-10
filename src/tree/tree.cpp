#include "tree.h"

bool Tree::contains(int id) const {
    return nodes.count(id) != 0;
}

std::optional<int> Tree::parent_for(int id) const {
    std::optional<int> parent;
    auto link = root;
    while (link && *link != id) {
        parent = link;
        const auto& children = nodes.at(*link);
        if (id < *link) link = children.left;
        else link = children.right;
    }
    return parent;
}

void Tree::insert(int id) {
    auto* link = slot(id);
    if (*link) return;
    nodes.emplace(id, Links{});
    *link = id;
}

std::optional<int> Tree::replacement_for(int id, bool predecessor) const {
    const auto& children = nodes.at(id);
    if (!children.left || !children.right) return std::nullopt;
    auto candidate = children.right;
    if (predecessor) candidate = children.left;
    while (true) {
        const auto& branch = nodes.at(*candidate);
        auto next = branch.left;
        if (predecessor) next = branch.right;
        if (!next) return candidate;
        candidate = next;
    }
}

void Tree::erase(int id, bool predecessor) {
    auto* link = slot(id);
    if (!*link) return;
    auto& children = nodes.at(id);
    if (!children.left) {
        *link = children.right;
    } else if (!children.right) {
        *link = children.left;
    } else {
        // Отсоединяем преемника (или предшественника при отказе).
        // Его процесс продолжает работать, меняются только маршруты сообщений.
        auto* candidate = &children.right;
        if (predecessor) candidate = &children.left;
        while (true) {
            auto& branch = nodes.at(**candidate);
            auto* next_link = &branch.left;
            if (predecessor) next_link = &branch.right;
            if (!*next_link) break;
            candidate = next_link;
        }
        const int replacement = **candidate;
        auto& next = nodes.at(replacement);
        if (predecessor) *candidate = next.left;
        else *candidate = next.right;
        next.left = children.left;
        next.right = children.right;
        *link = replacement;
    }
    nodes.erase(id);
}

std::vector<int> Tree::path(int id) const {
    std::vector<int> result;
    auto link = root;
    while (link) {
        result.push_back(*link);
        if (*link == id) return result;
        const auto& children = nodes.at(*link);
        if (id < *link) link = children.left;
        else link = children.right;
    }
    return {};
}

std::optional<int>* Tree::slot(int id) {
    auto* link = &root;
    while (*link && **link != id) {
        auto& children = nodes.at(**link);
        if (id < **link) link = &children.left;
        else link = &children.right;
    }
    return link;
}
