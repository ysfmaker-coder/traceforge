#pragma once
#include <array>
#include <cstddef>
#include <utility>
#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace traceforge {

inline constexpr std::uint64_t max_time = 9'000'000'000'000'000ULL;
inline constexpr std::size_t max_records = 200'000;
inline constexpr std::string_view header = "tick_us\tkind\tcpu_us\tmem_kib";

struct Event {
    std::uint64_t tick;
    std::string kind;
    std::uint32_t cpu;
    std::uint32_t memory;
    std::size_t line;
};

struct Query {
    std::uint64_t from{};
    std::uint64_t to{max_time};
    std::optional<std::string> kind;
};

struct Result {
    std::size_t count{};
    std::uint64_t sum_cpu{}, sum_memory{};
    std::uint32_t p50{}, p95{}, p99{}, max_cpu{}, peak_memory{};
    std::uint32_t first_cpu{};
    std::array<std::size_t,5> histogram{};
};

class Index {
public:
    explicit Index(std::vector<Event> events);
    [[nodiscard]] Result query(const Query& filter) const;
    [[nodiscard]] std::vector<Event> unusual(const Query& filter,
        std::size_t max_out = 20) const;
    [[nodiscard]] std::size_t size() const noexcept { return events_.size(); }
private:
    struct Bucket {
        std::vector<std::size_t> positions;
        std::vector<std::uint64_t> cpu_prefix{0};
        std::vector<std::uint64_t> mem_prefix{0};
    };
    std::vector<Event> events_;
    Bucket all_;
    std::map<std::string,Bucket,std::less<>> groups_;
    void add(Bucket& bucket, std::size_t i);
    [[nodiscard]] const Bucket* bucket(const Query& filter) const;
    [[nodiscard]] std::pair<std::size_t,std::size_t> bounds(
        const Bucket& entries, const Query& filter) const;
};

[[nodiscard]] std::vector<Event> parse(std::istream& in);
[[nodiscard]] std::uint64_t number(std::string_view name, std::uint64_t limit);
[[nodiscard]] bool valid_kind(std::string_view name) noexcept;
[[nodiscard]] std::uint32_t quantile(const std::vector<std::uint32_t>& sorted,
                                     std::uint32_t percent);
void synth(std::ostream& out,std::size_t count);

}
