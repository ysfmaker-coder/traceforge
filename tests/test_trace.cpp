#include "trace.hpp"
#include <algorithm>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>

using namespace traceforge;
unsigned checks=0;
void verify(bool b){if(!b)throw std::runtime_error("test failed at "+std::to_string(checks+1));++checks;}
void reject_text(std::string s,std::string_view message){
    std::istringstream in(s);
    bool hit=false;
    try{(void)parse(in);}
    catch(const std::runtime_error& e){hit=std::string_view(e.what()).find(message)!=std::string_view::npos;}
    verify(hit);
}
int main(){
    const std::string h(header);
    std::istringstream in("\xEF\xBB\xBF"+h+"\r\n10\tlogic\t3000\t12\r\n5\tio\t2000\t9");
    auto parsed=parse(in);
    verify(parsed.size()==2);
    Index fixture(parsed);
    const auto r=fixture.query({});
    verify(r.count==2);verify(r.first_cpu==2000);verify(r.sum_cpu==5000);
    verify(r.p50==2000);verify(r.p95==3000);verify(r.peak_memory==12);
    verify(fixture.query(Query{10,10,"logic"}).count==1);
    verify(fixture.query(Query{10,10,"missing"}).count==0);
    reject_text(h+"\n1\tlogic\t-1\t0","line 2");
    reject_text(h+"\n1\tlogic\t123\t9999999999","overflow");
    reject_text(h+"\n1\tlogic-extra\t123\t0\textra","extra");
    reject_text(h+"\n1\tlogic!\t123\t0","kind");
    reject_text(h+"\n"+std::string(161,'x'),"160");
    reject_text(h+std::string("\0",1),"NUL");
    reject_text("","header");
    std::vector<Event> spikes;
    for(std::uint64_t i=0;i<9;++i)spikes.push_back({i,"io",1000,1,static_cast<std::size_t>(i)});
    spikes.push_back({9,"io",4000,1,9});
    verify(Index(spikes).unusual({}).size()==1);
    verify(Index(spikes).unusual(Query{0,3,{}}).empty());
    std::mt19937 rng(0x61737472);
    std::vector<Event> large;
    for(std::size_t i=0;i<1000;++i){
        large.push_back({rng()%400,i%3==0?"io":"logic",
            static_cast<std::uint32_t>(rng()%60000),static_cast<std::uint32_t>(rng()%300000),i});
    }
    Index index(large);
    for(int i=0;i<1500;++i){
        std::uint64_t a=rng()%410,b=rng()%410;if(a>b)std::swap(a,b);
        Query f{a,b,i%3==0?std::optional<std::string>("io"):i%3==1?std::optional<std::string>("logic"):std::nullopt};
        Result v=index.query(f);
        std::uint64_t cpu=0,mem=0,peak=0;std::vector<std::uint32_t> stats;
        for(const auto&e:large)if(e.tick>=a&&e.tick<=b&&(!f.kind||*f.kind==e.kind)){
            cpu+=e.cpu;mem+=e.memory;peak=std::max<std::uint64_t>(peak,e.memory);stats.push_back(e.cpu);
        }
        std::sort(stats.begin(),stats.end());
        verify(v.count==stats.size()&&v.sum_cpu==cpu&&v.sum_memory==mem&&v.peak_memory==peak);
        verify(v.p50==quantile(stats,50)&&v.p95==quantile(stats,95)&&v.p99==quantile(stats,99));
    }
    std::ostringstream generated;synth(generated,100);
    std::istringstream gen(generated.str());
    verify(parse(gen).size()==100);
    std::cout<<"TraceForge: "<<checks<<" checks passed\n";
}
