#include "trace.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace traceforge {
namespace {
constexpr std::size_t max_line=160;
constexpr std::size_t max_groups=128;
constexpr std::uint64_t max_input=24*1024*1024;
constexpr std::array<std::uint32_t,4> cutoffs{1000,5000,15000,50000};

bool bounded_line(std::istream& in,std::string& out,std::uint64_t& total){
    out.clear();
    bool had=false;
    for(;;){
        int c=in.get();
        if(c==std::char_traits<char>::eof()){
            if(in.bad()||!in.eof())throw std::runtime_error("read failure");
            break;
        }
        had=true;
        if(++total>max_input)throw std::runtime_error("input exceeds 24 MiB");
        if(c=='\n')break;
        if(out.size()>=max_line)throw std::runtime_error("line exceeds 160 bytes");
        if(c==0)throw std::runtime_error("NUL in text input");
        out.push_back(static_cast<char>(c));
    }
    if(!out.empty()&&out.back()=='\r')out.pop_back();
    return had;
}
std::array<std::string_view,4> split(std::string_view s){
    std::array<std::string_view,4> fields{};
    for(std::size_t i=0;i<3;++i){
        auto pos=s.find('\t');
        if(pos==s.npos)throw std::runtime_error("expected four TSV fields");
        fields[i]=s.substr(0,pos);s.remove_prefix(pos+1);
    }
    if(s.find('\t')!=s.npos)throw std::runtime_error("extra TSV field");
    fields[3]=s;return fields;
}
}

std::uint64_t number(std::string_view s,std::uint64_t limit){
    if(s.empty())throw std::runtime_error("missing number");
    std::uint64_t n{};
    const auto [ptr,ec]=std::from_chars(s.data(),s.data()+s.size(),n);
    if(ec!=std::errc{}||ptr!=s.data()+s.size()||n>limit)
        throw std::runtime_error("invalid number or overflow");
    return n;
}
bool valid_kind(std::string_view s) noexcept{
    if(s.empty()||s.size()>24) return false;
    for(char c:s)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;
    return true;
}
std::vector<Event> parse(std::istream& in){
    std::string line;
    std::uint64_t total=0;
    if(!bounded_line(in,line,total))throw std::runtime_error("missing TSV header");
    if(line.starts_with("\xEF\xBB\xBF"))line.erase(0,3);
    if(line!=header)throw std::runtime_error("unexpected header");
    std::vector<Event> data;
    for(std::size_t n=2;;++n){
        try{
            if(!bounded_line(in,line,total))break;
            if(data.size()>=max_records)throw std::runtime_error("too many records");
            const auto col=split(line);
            if(!valid_kind(col[1]))throw std::runtime_error("invalid event kind");
            data.push_back(Event{number(col[0],max_time),std::string(col[1]),
                static_cast<std::uint32_t>(number(col[2],10'000'000)),
                static_cast<std::uint32_t>(number(col[3],4'000'000'000)),n});
        }catch(const std::runtime_error& e){
            throw std::runtime_error("line "+std::to_string(n)+": "+e.what());
        }
    }
    return data;
}

std::uint32_t quantile(const std::vector<std::uint32_t>& sorted,std::uint32_t percent){
    if(sorted.empty())return 0;
    if(percent<1||percent>100)throw std::logic_error("bad percentile");
    const std::size_t rank=(sorted.size()*percent+99)/100;
    return sorted.at(rank-1);
}

Index::Index(std::vector<Event> events):events_(std::move(events)){
    if(events_.size()>max_records)throw std::runtime_error("too many records");
    std::stable_sort(events_.begin(),events_.end(),[](const Event& a,const Event& b){
        return a.tick<b.tick;
    });
    for(std::size_t i=0;i<events_.size();++i){
        const auto& e=events_[i];
        if(!valid_kind(e.kind)||e.tick>max_time||e.cpu>10'000'000||e.memory>4'000'000'000U)
            throw std::runtime_error("invalid event in index");
        add(all_,i);
        auto pos=groups_.find(e.kind);
        if(pos==groups_.end()){
            if(groups_.size()>=max_groups)throw std::runtime_error("too many kinds");
            pos=groups_.try_emplace(e.kind).first;
        }
        add(pos->second,i);
    }
}
void Index::add(Bucket& b,std::size_t i){
    b.positions.push_back(i);
    b.cpu_prefix.push_back(b.cpu_prefix.back()+events_[i].cpu);
    b.mem_prefix.push_back(b.mem_prefix.back()+events_[i].memory);
}
const Index::Bucket* Index::bucket(const Query& f) const{
    if(f.from>f.to||f.to>max_time)throw std::runtime_error("invalid window");
    if(!f.kind)return &all_;
    if(!valid_kind(*f.kind))throw std::runtime_error("invalid kind");
    auto p=groups_.find(*f.kind);
    return p==groups_.end()?nullptr:&p->second;
}
std::pair<std::size_t,std::size_t> Index::bounds(const Bucket& b,const Query& f) const{
    const auto first=std::lower_bound(b.positions.begin(),b.positions.end(),f.from,
        [&](std::size_t i,std::uint64_t value){return events_[i].tick<value;});
    const auto last=std::upper_bound(first,b.positions.end(),f.to,
        [&](std::uint64_t value,std::size_t i){return value<events_[i].tick;});
    return {static_cast<std::size_t>(first-b.positions.begin()),static_cast<std::size_t>(last-b.positions.begin())};
}
Result Index::query(const Query& f)const{
    Result r;
    auto b=bucket(f);
    if(!b)return r;
    const auto [a,z]=bounds(*b,f);
    if(a==z)return r;
    r.count=z-a;
    r.sum_cpu=b->cpu_prefix[z]-b->cpu_prefix[a];
    r.sum_memory=b->mem_prefix[z]-b->mem_prefix[a];
    r.first_cpu=events_[b->positions[a]].cpu;
    std::vector<std::uint32_t> cpu;
    cpu.reserve(r.count);
    for(auto i=a;i<z;++i){
        const auto& e=events_[b->positions[i]];
        cpu.push_back(e.cpu);
        r.peak_memory=std::max(r.peak_memory,e.memory);
        auto bucket_pos=std::lower_bound(cutoffs.cbegin(),cutoffs.cend(),e.cpu)-cutoffs.cbegin();
        ++r.histogram[static_cast<std::size_t>(bucket_pos)];
    }
    std::sort(cpu.begin(),cpu.end());
    r.p50=quantile(cpu,50);r.p95=quantile(cpu,95);r.p99=quantile(cpu,99);r.max_cpu=cpu.back();
    return r;
}
std::vector<Event> Index::unusual(const Query& f,std::size_t max_out) const{
    auto b=bucket(f);
    if(!b||max_out==0)return {};
    auto [a,z]=bounds(*b,f);
    if(z-a<5)return {};
    std::vector<std::uint32_t> cpu;
    cpu.reserve(z-a);
    for(auto i=a;i<z;++i)cpu.push_back(events_[b->positions[i]].cpu);
    std::sort(cpu.begin(),cpu.end());
    const auto center=quantile(cpu,50);
    for(auto& value:cpu)value=value>center?value-center:center-value;
    std::sort(cpu.begin(),cpu.end());
    const auto mad=quantile(cpu,50);
    // Fixed engineering floor avoids flagging insignificant jitter when MAD == 0.
    const auto threshold=static_cast<std::uint64_t>(center)+std::max<std::uint64_t>(1500,6ULL*mad);
    std::vector<Event> result;
    for(auto i=a;i<z&&result.size()<max_out;++i){
        const auto& e=events_[b->positions[i]];
        if(e.cpu>threshold)result.push_back(e);
    }
    return result;
}

void synth(std::ostream& out,std::size_t count){
    if(count>max_records)throw std::runtime_error("too many synthetic rows");
    out<<header<<'\n';
    for(std::size_t i=0;i<count;++i){
        const char* label=i%3==0?"logic":i%3==1?"render":"io";
        const auto cpu=950+i%11*330+(i%197==0?17000:0);
        out<<i*50000<<'\t'<<label<<'\t'<<cpu<<'\t'<<32768+i%100<<'\n';
    }
    if(!out)throw std::runtime_error("cannot write output");
}
}
