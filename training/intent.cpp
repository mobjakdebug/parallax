// Train the nonlinear move prior by conditional likelihood. Each softmax
// ranges over the actual legal moves, so rare underpromotions and forced
// choices require no special policy head. All inputs are position-local.
#include "corpus.hpp"
#include "checkpoint.hpp"
#include "intent.hpp"

#include <chrono>
#include <charconv>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numeric>
#include <random>

using namespace parallax;
using namespace parallax::intent;
using namespace parallax::training;

namespace {
struct PositionRow {
    Position p;
    Move last, answer;
    int rating;
};
using Data = std::vector<PositionRow>;

void load(Data& data, const char* path, int limit, std::mt19937& rng) {
    const auto start = Position::parse(StartFen);
    int n = 0;
    readGames(path,[&](Record g, const std::vector<Ply>& moves) {
        if (n >= limit || g.duration < 180) return;
        int idx = rng()%g.length, elo = g.elo[idx%2];
        if (elo < 400 || elo > 2800 || (idx >= 2 && moves[idx-2].seconds < 10)) return;
        Position p = start;
        for (int i = 0; i < idx; ++i) p.play(moves[i].move);
        MoveList legal;
        p.generate(legal);
        if (legal.n < 2) return;
        if (!legal.contains(moves[idx].move)) throw std::runtime_error("missing move");
        data.push_back({p,idx ? moves[idx-1].move : Move{},moves[idx].move,elo});
        ++n;
    });
    std::cerr << path << ": " << n << " decisions\n";
}

struct Metrics {
    int n = 0, hit = 0;
    double nll = 0;
    void add(float* scores, const MoveList& moves, Move answer) {
        ++n;
        int played = std::find(moves.begin(),moves.end(),answer)-moves.begin();
        hit += std::max_element(scores,scores+moves.n)-scores == played;
        float actual = scores[played];
        nll += notice::softmax(scores,moves.n)-actual;
    }
    void show() const { std::cerr << " n=" << n << " nll=" << nll/n << " top1=" << double(hit)/n << '\n'; }
};

struct Model {
    Network weights{}, gradient{}, momentum{}, velocity{};
    int step = 0;
    explicit Model(std::mt19937& rng) {
        std::normal_distribution<float> normal;
        for (auto& row : weights.embedding) for (float& x : row) x = .035f*normal(rng);
        for (auto& row : weights.projection) for (float& x : row) x = .16f*normal(rng);
        for (auto& row : weights.output) for (float& x : row) x = .11f*normal(rng);
        weights.offset.fill(.2f);
    }
    void decision(const PositionRow& row, Metrics* stats) {
        const auto& p = row.p;
        MoveList moves;
        p.generate(moves);
        notice::Context ctx(p,row.last);
        Coefficients mix = condition(p,row.rating);
        Mid out = combine(weights,mix);
        float scores[256];
        Forward states[256];
        std::vector<Features> features;
        features.reserve(moves.n);
        for (int i = 0; i < moves.n; ++i) {
            features.emplace_back(ctx,moves[i]);
            scores[i] = states[i].compute(weights,features.back(),out);
        }
        if (stats) { stats->add(scores,moves,row.answer); return; }
        notice::softmax(scores,moves.n);
        Mid outGrad{};
        for (int i = 0; i < moves.n; ++i) {
            const auto& state = states[i];
            const auto& feature = features[i];
            float d = scores[i]-int(moves[i] == row.answer);
            Vector delta{};
            for (int j = 0; j < Hidden; ++j) {
                outGrad[j] += d*state.b[j];
                if (state.b[j] <= 0 || state.b[j] >= 6) continue;
                float g = d*out[j];
                gradient.offset[j] += g;
                for (int k = 0; k < Width; ++k) {
                    delta[k] += g*weights.projection[j][k];
                    gradient.projection[j][k] += g*state.a[k];
                }
            }
            for (int k = 0; k < Width; ++k) if (state.a[k] <= 0 || state.a[k] >= 4) delta[k] = 0;
            for (int j = 0; j < Dense; ++j) if (feature.x[j]) {
                for (int k = 0; k < Width; ++k) gradient.embedding[j][k] += feature.x[j]*delta[k];
            }
            for (auto key : feature.index) for (int k = 0; k < Width; ++k) gradient.embedding[key][k] += delta[k];
        }
        for (int i = 0; i < Channels; ++i) for (int j = 0; j < Hidden; ++j)
            gradient.output[i][j] += mix[i]*outGrad[j];
    }
    void update(float rate, int n) {
        ++step;
        float lr = rate * std::sqrt(1-std::pow(.999,step))/(1-std::pow(.9,step));
        auto adam = [=](auto& w, auto& grad, auto& m, auto& v, float reg) {
            for (std::size_t j = 0; j < w.size(); ++j) {
                float g = grad[j]/n + reg*w[j];
                m[j] = .9f*m[j]+.1f*g;
                v[j] = .999f*v[j]+.001f*g*g;
                w[j] -= lr*m[j]/(std::sqrt(v[j])+1e-7f);
                grad[j] = 0;
            }
        };
        for (int i = 0; i < Inputs; ++i)
            adam(weights.embedding[i],gradient.embedding[i],momentum.embedding[i],velocity.embedding[i],
                 i >= Route && i < Capture ? .00004f : .000005f);
        for (int i = 0; i < Hidden; ++i)
            adam(weights.projection[i],gradient.projection[i],momentum.projection[i],velocity.projection[i],.00001f);
        for (int i = 0; i < Channels; ++i)
            adam(weights.output[i],gradient.output[i],momentum.output[i],velocity.output[i],.00001f);
        adam(weights.offset,gradient.offset,momentum.offset,velocity.offset,.00001f);
    }
    void initialize(const std::string& path) {
        std::ifstream in(path);
        std::string line;
        auto read = [&](auto& row) {
            while (std::getline(in,line) && (line == "{" || line == "}," || line.starts_with("//"))) {}
            if (!in || line.empty() || line.front() != '{') throw std::runtime_error("missing weight row");
            const char* s = line.data()+1;
            const char* end = line.data()+line.size();
            for (auto& x : row) {
                auto [stop,ec] = std::from_chars(s,end,x);
                if (ec != std::errc{} || end-stop < 2 || stop[0] != 'f' || stop[1] != ',')
                    throw std::runtime_error("invalid coefficient");
                s = stop+2;
            }
            if (std::string_view(s,end-s) != "},") throw std::runtime_error("wrong row width");
        };
        for (auto& r : weights.embedding) read(r);
        for (auto& r : weights.projection) read(r);
        read(weights.offset);
        for (auto& r : weights.output) read(r);
        if (!std::getline(in,line) || line != "}," || in.peek() != EOF) throw std::runtime_error("wrong model size");
    }
    void save(const char* path) {
        AtomicOutput file(path);
        file << "// Generated by training/intent.cpp. Piece relations, projection and conditional readout.\n";
        file << std::fixed << std::setprecision(5);
        auto emit = [&](const auto& row) {
            file << '{';
            for (float x : row) file << x << "f,";
            file << "},\n";
        };
        file << "{\n";
        for (auto& r : weights.embedding) emit(r);
        file << "},\n{\n";
        for (auto& r : weights.projection) emit(r);
        file << "},\n";
        emit(weights.offset);
        file << "{\n";
        for (auto& r : weights.output) emit(r);
        file << "},\n";
        file.publish();
    }
};
} // namespace

int main(int argc, char** argv) try {
    std::string initial, checkpoint;
    float rate0 = .003f;
    while (argc >= 3 && std::string_view(argv[1]).starts_with("--")) {
        auto flag = std::string_view(argv[1]);
        if (flag == "--init") initial = argv[2];
        else if (flag == "--checkpoint") checkpoint = argv[2];
        else if (flag == "--rate") rate0 = std::stof(argv[2]);
        else throw std::runtime_error("unknown option");
        argc -= 2; argv += 2;
    }
    if (argc < 6) {
        std::cerr << "usage: intent [--init MODEL.inc] [--rate LR] [--checkpoint FILE] "
                     "OUTPUT.inc EPOCHS POSITIONS_PER_MONTH VALID.games TRAIN.games ...\n";
        return 1;
    }
    int epochs = std::stoi(argv[2]), cap = std::stoi(argv[3]);
    if (epochs < 1 || cap < 1 || rate0 <= 0 || rate0 > .1f) throw std::runtime_error("invalid training parameters");
    std::mt19937 rng(61483);
    Data valid, train;
    valid.reserve(30000);
    train.reserve(std::size_t(argc-5)*cap);
    load(valid,argv[4],30000,rng);
    for (int i = 5; i < argc; ++i) load(train,argv[i],cap,rng);
    if (train.empty() || valid.empty()) throw std::runtime_error("empty corpus");
    std::vector<std::size_t> order(train.size());
    std::iota(order.begin(),order.end(),0);
    auto model = std::make_unique<Model>(rng);
    if (!initial.empty()) model->initialize(initial);
    Checkpoint state(checkpoint,"intent-1 "+std::to_string(rate0)+" "+initial,epochs,train.size(),argc-4,argv+4);
    state.restore(model->step,model->weights,model->momentum,model->velocity);
    if (state.epoch) std::cerr << "Restored epoch " << state.epoch << '\n';
    if (state.epoch == epochs) model->save(argv[1]);
    for (int epoch = 0; epoch < epochs; ++epoch) {
        auto start = std::chrono::steady_clock::now();
        std::shuffle(order.begin(),order.end(),rng);
        if (epoch < state.epoch) continue;
        int batch = 0;
        float rate = rate0*(.08f+.92f*std::pow(.5f+.5f*std::cos(3.14159265f*epoch/epochs),.8f));
        for (auto i : order) {
            model->decision(train[i],nullptr);
            if (++batch == 1024) { model->update(rate,batch); batch = 0; }
        }
        if (batch) model->update(rate,batch);
        Metrics result;
        for (auto& row : valid) model->decision(row,&result);
        std::cerr << "epoch " << epoch+1 << ", " << std::chrono::duration<double>(
            std::chrono::steady_clock::now()-start).count() << "s";
        result.show();
        state.save(epoch+1,model->step,model->weights,model->momentum,model->velocity);
        model->save(argv[1]);
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
}
