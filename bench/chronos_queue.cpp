#include "basalt/chronos/simulation.hpp"
#include <chrono>
#include <iostream>
#include <queue>
#include <set>

using namespace basalt::chronos;
using Item = Agenda::Item;
namespace {
struct Ascending {
    bool operator()(const Item& a, const Item& b) const { return a.key < b.key; }
};
struct Descending {
    bool operator()(const Item& a, const Item& b) const { return a.key > b.key; }
};
using Heap = std::priority_queue<Item, std::vector<Item>, Descending>;
using Tree = std::multiset<Item, Ascending>;

Item make_event(std::uint64_t n, Instant now) {
    const auto actor = n % 96 + 1;
    const auto t = advance(now, Delay(static_cast<std::int64_t>(mix(n) % 64)));
    return {{t, 0, Phase::Arrival, arrival_rank(42, t, actor, n), {n}}, now, {}, actor, Instruction{}};
}
void insert(Heap& heap, Item item) { heap.push(std::move(item)); }
void insert(Tree& tree, Item item) { tree.insert(std::move(item)); }
Key pop(Heap& heap) { const auto k = heap.top().key; heap.pop(); return k; }
Key pop(Tree& tree) { const auto k = tree.begin()->key; tree.erase(tree.begin()); return k; }

template<class Queue>
std::uint64_t run(std::uint64_t depth, std::string_view label) {
    Queue queue;
    for (std::uint64_t i=1; i<=depth; ++i) insert(queue, make_event(i, Instant(1)));
    std::uint64_t checksum{};
    const auto start = std::chrono::steady_clock::now();
    for (std::uint64_t i=1; i<=200000; ++i) {
        const auto key = pop(queue);
        checksum = mix(checksum ^ key.id.value);
        insert(queue, make_event(i+depth, key.time));
    }
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count();
    std::cout << label << ',' << depth << ',' << us << ',' << checksum << '\n';
    return checksum;
}
} // namespace

int main() {
    std::cout << "queue,depth,host_us,checksum\n";
    for (auto depth : {96U, 4096U, 65536U}) {
        const auto expected = run<Heap>(depth, "heap");
        if (run<Tree>(depth, "multiset") != expected) return 1;
    }
}
