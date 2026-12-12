#include "trace.hpp"

#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {
using namespace traceforge;

Index load(const char* path){
    std::ifstream in(path,std::ios::binary);
    if(!in)throw std::runtime_error("cannot open input");
    return Index(parse(in));
}

struct Options { Query filter; bool json=false; };
Options options(int start,int argc,char*argv[]){
    Options opt;
    bool from=false,to=false;
    for(int i=start;i<argc;++i){
        std::string_view key=argv[i];
        if(key=="--json"){opt.json=true;continue;}
        if(i+1==argc)throw std::runtime_error("option without value");
        std::string_view value=argv[++i];
        if(key=="--from"&&!from){opt.filter.from=number(value,max_time);from=true;}
        else if(key=="--to"&&!to){opt.filter.to=number(value,max_time);to=true;}
        else if(key=="--kind"&&!opt.filter.kind&&valid_kind(value))opt.filter.kind=value;
        else throw std::runtime_error("unexpected or duplicate option");
    }
    return opt;
}

void result(const Result& r, bool json){
    if(json){
        std::cout<<"{\"count\":"<<r.count<<",\"sum_cpu_us\":"<<r.sum_cpu
            <<",\"sum_memory_kib\":"<<r.sum_memory<<",\"p50_us\":"<<r.p50
            <<",\"p95_us\":"<<r.p95<<",\"p99_us\":"<<r.p99
            <<",\"max_cpu_us\":"<<r.max_cpu<<",\"peak_memory_kib\":"<<r.peak_memory
            <<",\"histogram\":[";
        for(std::size_t i=0;i<r.histogram.size();++i){if(i)std::cout<<',';std::cout<<r.histogram[i];}
        std::cout<<"]}\n";
    }else{
        std::cout<<"Events: "<<r.count<<'\n';
        if(!r.count){std::cout<<"Empty window. Percentiles not applicable.\n";return;}
        std::cout<<std::fixed<<std::setprecision(2)
            <<"CPU mean (us): "<<static_cast<double>(r.sum_cpu)/static_cast<double>(r.count)<<'\n'
            <<"CPU p50/p95/p99/max (us): "<<r.p50<<'/'<<r.p95<<'/'<<r.p99<<'/'<<r.max_cpu<<'\n'
            <<"Peak memory (KiB): "<<r.peak_memory<<'\n'
            <<"CPU histogram <=1ms / <=5ms / <=15ms / <=50ms / >50ms:";
        for(auto n:r.histogram)std::cout<<' '<<n;
        std::cout<<'\n';
    }
}

void compare(const Result&a,const Result&b,bool json){
    auto delta=static_cast<std::int64_t>(b.p95)-static_cast<std::int64_t>(a.p95);
    const bool enough=a.count>=5&&b.count>=5&&a.p95>0;
    const bool flag=enough&&static_cast<std::uint64_t>(b.p95)*100>=static_cast<std::uint64_t>(a.p95)*115;
    if(json){
        std::cout<<"{\"baseline_count\":"<<a.count<<",\"candidate_count\":"<<b.count
                 <<",\"baseline_p95_us\":"<<a.p95<<",\"candidate_p95_us\":"<<b.p95
                 <<",\"p95_delta_us\":"<<delta<<",\"review\":"
                 <<(enough?(flag?"true":"false"):"null")<<"}\n";
    }else{
        std::cout<<"p95 baseline/candidate (us): "<<a.p95<<'/'<<b.p95
                 <<"  delta: "<<delta<<'\n';
        if(!enough)std::cout<<"Insufficient non-zero baseline or fewer than five events in a window.\n";
        else std::cout<<(flag?"Review: candidate p95 >= 115% of baseline.\n":
                               "No 15% p95 increase detected.\n");
    }
}

void help(){
    std::cerr<<"TraceForge: LOCAL trace analysis\n"
             <<"  traceforge summarize INPUT [--from US --to US --kind NAME --json]\n"
             <<"  traceforge hotspots INPUT [--from US --to US --kind NAME --json]\n"
             <<"  traceforge compare OLD NEW [--from US --to US --kind NAME --json]\n"
             <<"  traceforge synth COUNT > trace.tsv\n";
}
}

int main(int argc,char**argv){
    if(argc<3){help();return 2;}
    try{
        std::string_view cmd=argv[1];
        if(cmd=="synth"&&argc==3){
            traceforge::synth(std::cout,static_cast<std::size_t>(traceforge::number(argv[2],traceforge::max_records)));return 0;
        }
        if(cmd=="compare"&&argc>=4){
            auto opt=options(4,argc,argv);
            compare(load(argv[2]).query(opt.filter),load(argv[3]).query(opt.filter),opt.json);
            return 0;
        }
        if(cmd=="summarize"||cmd=="hotspots"){
            auto opt=options(3,argc,argv);auto ix=load(argv[2]);
            if(cmd=="summarize"){result(ix.query(opt.filter),opt.json);return 0;}
            const auto found=ix.unusual(opt.filter);
            if(opt.json)std::cout<<'[';
            bool first=true;
            for(const auto& e:found){
                if(opt.json){
                    if(!first)std::cout<<',';
                    std::cout<<"{\"tick_us\":"<<e.tick<<",\"kind\":\""<<e.kind
                             <<"\",\"cpu_us\":"<<e.cpu<<",\"line\":"<<e.line<<'}';
                }else std::cout<<e.tick<<'\t'<<e.kind<<'\t'<<e.cpu<<'\t'<<e.line<<'\n';
                first=false;
            }
            if(opt.json)std::cout<<"]\n";
            if(!opt.json&&found.empty())std::cout<<"No hot spots shown by this heuristic.\n";
            return 0;
        }
        help();return 2;
    }catch(const std::exception& e){
        std::cerr<<"TraceForge: "<<e.what()<<'\n';return 1;
    }
}
