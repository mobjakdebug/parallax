// Fit a small conditional model of quiet moves selected by deep analysis.
// This packer shares the PV input stream with training/analysis.cpp. Only
// the top variation supplies actions; alternate first moves are not labels.
#include "checkpoint.hpp"
#include "notice.hpp"
#include "ordering.hpp"

#include <iostream>
#include <numeric>
#include <random>
#include <unordered_set>

using namespace parallax;
using namespace parallax::training;

namespace {
struct Example { Position pos; Move move; };
std::mt19937 rng(9465);
struct Sample {
    std::size_t size;
    std::vector<Example> rows;
    std::uint64_t total = 0;
    explicit Sample(std::size_t n) : size(n) { rows.reserve(n); }
    void offer(const Position& p, Move m) {
        ++total;
        if (rows.size() < size) rows.push_back({p,m});
        else if (auto i = rng()%total; i < size) rows[i] = {p,m};
    }
};

void collect(Sample& train, Sample& test, int n, char** paths) {
    std::string row;
    std::unordered_set<Bits> exclude;
    for (int i = 0; i < n; ++i) {
        std::ifstream suite(paths[i]);
        if (!std::getline(suite,row)) throw std::runtime_error("missing exclusion file");
        while (std::getline(suite,row)) {
            auto begin = row.find('\t', row.find('\t')+1)+1;
            exclude.insert(Position::parse(row.substr(begin, row.find('\t',begin)-begin)).key);
        }
    }
    std::vector<Bits> seen(1<<23);
    while (std::getline(std::cin,row)) {
        std::string_view line(row);
        auto tab = line.find('\t');
        if (tab == line.npos) continue;
        Position p;
        try { p = Position::parse(line.substr(0,tab)); }
        catch (const std::invalid_argument&) { continue; }
        if (exclude.contains(p.key)) continue;
        line.remove_prefix(tab+1);
        line = line.substr(0,line.find('\t'));
        auto start = line.find(' ');
        if (start == line.npos) continue;
        line.remove_prefix(start+1);
        int previous = -3;
        for (int ply = 0; ply < 8 && !line.empty(); ++ply) {
            auto end = line.find(' ');
            auto next = line.substr(0,end);
            line = end == line.npos ? std::string_view() : line.substr(end+1);
            Move m = p.parseUci(next);
            if (!m && next.size() == 4 && next[0] == 'e' && next[1] == next[3] &&
                (next[2] == 'a' || next[2] == 'h')) {
                std::string castle(next);
                castle[2] = next[2] == 'h' ? 'g' : 'c';
                m = p.parseUci(castle);
                if (m.flag() != Move::Castle) break;
            }
            if (!m) break;
            if (!p.tactical(m) && p.population >= 5 && ply-previous >= 3 && !exclude.contains(p.key)) {
                auto& slot = seen[p.key & (seen.size()-1)];
                if (slot != p.key) {
                    slot = p.key;
                    // A repeated position cannot cross the validation split.
                    ((p.key >> 59) == 0 ? test : train).offer(p,m);
                    previous = ply;
                }
            }
            p.play(m);
        }
    }
    if (!std::cin.eof() || train.rows.empty() || test.rows.empty()) throw std::runtime_error("empty PV input");
    std::cerr << "order: " << train.rows.size() << " training and " << test.rows.size() << " validation positions\n";
}

struct Model {
    using Weights = std::array<float,ordering::Size>;
    Weights w{}, grad{}, mom{}, var{};
    int step = 0;
    void update(int n, float lr) {
        ++step;
        lr *= std::sqrt(1-std::pow(.999,step))/(1-std::pow(.9,step));
        for (int i = 0; i < ordering::Size; ++i) {
            float g = grad[i]/n + .000008f*w[i];
            mom[i] = .9f*mom[i]+.1f*g;
            var[i] = .999f*var[i]+.001f*g*g;
            w[i] -= lr*mom[i]/(std::sqrt(var[i])+1e-7f);
            grad[i] = 0;
        }
    }
    void epoch(const Sample& data, float lr) {
        std::vector<int> order(data.rows.size());
        std::iota(order.begin(),order.end(),0);
        if (lr) std::shuffle(order.begin(),order.end(),rng);
        int batch = 0, tested = 0, hit = 0;
        double rank = 0, loss = 0;
        for (int idx : order) {
            const auto& [p,best] = data.rows[idx];
            MoveList moves;
            p.generate(moves);
            ordering::Map map(p);
            // Match the feature map used by search when adding new terms.
            decltype(map.indices(p,best,false)) inputs[256];
            float scores[256];
            int target = -1, n = 0;
            for (Move m : moves) if (!p.tactical(m)) {
                if (m == best) target = n;
                inputs[n] = map.indices(p,m,map.checks.gives(p,m));
                float sum = 0;
                for (int key : inputs[n]) sum += w[key];
                scores[n++] = sum;
            }
            if (target < 0) throw std::runtime_error("illegal quiet move");
            if (n < 2) continue;
            if (!lr) {
                float actual = scores[target];
                ++tested;
                hit += std::max_element(scores,scores+n)-scores == target;
                rank += 1 + std::count_if(scores,scores+n,[actual](float x) { return x > actual; });
                loss += notice::softmax(scores,n)-actual;
                continue;
            }
            notice::softmax(scores,n);
            for (int i = 0; i < n; ++i) {
                float d = scores[i] - int(i == target);
                for (int key : inputs[i]) grad[key] += d;
            }
            if (++batch == 2048) { update(batch,lr); batch = 0; }
        }
        if (batch) update(batch,lr);
        if (!lr) std::cerr << "n=" << tested << " nll=" << loss/tested << " top1=" << double(hit)/tested
                           << " mean rank=" << rank/tested << '\n';
    }
    void save(const char* name) const {
        AtomicOutput out(name);
        out << "// Generated by training/order.cpp. Conditional quiet-move logits, scaled by 1024.\n";
        for (int i = 0; i < ordering::Size; ++i) {
            out << std::lround(w[i]*1024) << ',';
            if (i%24 == 23) out << '\n';
        }
        out << '\n';
        out.publish();
    }
};
} // namespace

int main(int argc, char** argv) try {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    if (argc < 4) throw std::runtime_error("usage: order OUT.inc COUNT EXCLUDE.tsv ...");
    int cap = std::stoi(argv[2]);
    if (cap < 1) throw std::runtime_error("expected positive sample count");
    Sample train(cap), test(50000);
    collect(train,test,argc-3,argv+3);
    Model model;
    for (int i = 0; i < 10; ++i) {
        model.epoch(train,.032f*std::pow(.05f,i/10.f));
        model.epoch(test,0);
    }
    model.save(argv[1]);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
}
