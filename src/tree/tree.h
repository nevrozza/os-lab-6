#pragma once
#include <map>
#include <optional>
#include <vector>

// The tree describes message routes, not the OS parent-child hierarchy.
class Tree {
    struct Links {
        std::optional<int> left, right;
    };
    std::map<int, Links> nodes;
    std::optional<int> root;
    std::optional<int>* slot(int id);
public:
    bool contains(int id) const;
    std::optional<int> parent_for(int id) const;
    void insert(int id);
    std::optional<int> replacement_for(int id, bool predecessor = false) const;
    void erase(int id, bool predecessor = false);
    std::vector<int> path(int id) const;
};
