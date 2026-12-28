// Sparse, factorized, single-hidden-layer training. The shared and
// region-specific projections are added together on export. No training
// frameworks, accelerators, or pre-existing network files are required.
#include "network.hpp"
#include "sample.hpp"
#include "checkpoint.hpp"
#include "chunks.hpp"

#include <chrono>
#include <charconv>
#include <iomanip>
#include <numeric>

using namespace parallax;
using namespace parallax::net;
using namespace parallax::training;

namespace {

using Vec = std::array<float, Width>;
constexpr int Shared = Regions * Squares;
constexpr int Bias = Shared + Squares;
constexpr int Output = Bias + 1;
constexpr int Rows = Output + Heads * 2;
constexpr int Batch = 8192;
constexpr float Cp = 128;

// Optional probability-space objective. p(x) is the expected game score;
// split draws evenly. The derivative of binary cross entropy through the
// logistic link is p(prediction)-p(target), even with soft outcome labels.
float outcomeWeight = 0, logisticScale = 0, learningRate = .0018f, robust = 0;
float probability(float cp) { return 1.f/(1.f + std::exp(-cp/logisticScale)); }
float target(const TrainingRow& ex) {
    float cp = probability(ex.cp);
    if (ex.outcome() < -1) return cp;
    float outcome = .5f*(ex.outcome()+1);
    return cp + outcomeWeight*(outcome-cp);
}

using Example = TrainingRow;

using Dataset = std::vector<PackedRow>;

Dataset collect(char** paths, int n, bool stream = false) {
    Dataset data;
    std::size_t reserve = 0;
    for (int i = 0; i < n; ++i) {
        std::string_view path(paths[i]);
        if (stream && path.ends_with(".compact")) continue;
        std::ifstream file(paths[i],std::ios::binary | std::ios::ate);
        if (!file) throw std::runtime_error("cannot open corpus");
        if (path.ends_with(".rows") || path.ends_with(".compact")) {
            auto stride = path.ends_with(".rows") ? sizeof(Example) : sizeof(PackedRow);
            if (file.tellg() % stride) throw std::runtime_error("invalid training rows");
            reserve += file.tellg() / stride;
            continue;
        }
        // Packed self-play games have many more annotations per byte.
        reserve += file.tellg() / (path.ends_with(".self") ? 8 : 72) + 5000;
    }
    data.reserve(reserve);
    for (int i = 0; i < n; ++i) {
        std::string_view path(paths[i]);
        if (path.ends_with(".compact")) {
            if (stream) continue;
            std::ifstream file(paths[i], std::ios::binary | std::ios::ate);
            std::size_t count = file.tellg() / sizeof(PackedRow), offset = data.size();
            data.resize(offset + count);
            file.seekg(0);
            if (!file.read(reinterpret_cast<char*>(data.data()+offset), count*sizeof(PackedRow)))
                throw std::runtime_error("cannot read training rows");
            for (std::size_t j = offset; j < data.size(); ++j)
                if (!data[j].valid()) throw std::runtime_error("invalid training row");
            std::cerr << paths[i] << ": " << count << " PV samples\n";
            continue;
        }
        if (path.ends_with(".rows")) {
            std::ifstream file(paths[i], std::ios::binary);
            auto before = data.size();
            Example row;
            while (file.read(reinterpret_cast<char*>(&row),sizeof(row))) data.emplace_back(row);
            if (!file.eof() || file.gcount()) throw std::runtime_error("cannot read training rows");
            std::cerr << paths[i] << ": " << data.size()-before << " PV samples\n";
            continue;
        }
        const bool generated = path.ends_with(".self");
        values(paths[i], [&](const Position& p, int cp, int outcome) {
            data.emplace_back(p,cp,generated ? outcome : -2);
        });
    }
    return data;
}

struct alignas(64) Weights {
    Vec row[Rows];
};
Weights w{}, grad{}, momentum{}, variance{};
alignas(64) Vec folded[Shared];

// The projection factors are constant during a batch. Combine them once,
// and sum their gradients by square once before the optimizer update.
void fold() {
    for (int i = 0; i < Shared; ++i) for (int j = 0; j < Width; ++j)
        folded[i][j] = w.row[i][j] + w.row[Shared + i % Squares][j];
}

struct Forward {
    Vec accum[2];
    int indices[2][36];
    int output[2], active;

    float compute(const Example& ex, int rights) {
        float result = 0;
        for (Color c : {White, Black}) {
            auto& y = accum[c];
            y = w.row[Bias];
            View view(relative(c, ex.inputs[c] & 63));
            for (int i = 0; i < ex.n; ++i) {
                int base = c == White ? ex.inputs[i] : inverse(ex.inputs[i]);
                int idx = view.index(base);
                indices[c][i] = idx;
                for (int j = 0; j < Width; ++j) y[j] += folded[idx][j];
            }
            active = ex.n;
            if constexpr (Castling) {
                Bits flags = rights;
                while (flags) {
                    int psq = castleFeature(pop(flags));
                    int idx = view.index(c == White ? psq : inverse(psq));
                    indices[c][active++] = idx;
                    for (int j = 0; j < Width; ++j) y[j] += folded[idx][j];
                }
            }
            output[c] = Output + 2*head(ex.n) + (c != ex.side());
            const auto& weights = w.row[output[c]];
            float sum = 0;
            for (int j = 0; j < Width; ++j) {
                y[j] = std::clamp(y[j], 0.f, 1.f);
                sum += weights[j] * y[j] * y[j];
            }
            result += c == White ? sum : -sum;
        }
        return ex.base + Cp * result;
    }
    void train(const Example& ex, int rights) {
        float value = compute(ex,rights), err = value - ex.cp;
        float deriv;
        if (logisticScale > 0) {
            float diff = probability(value)-target(ex);
            // Bound the influence of single catastrophic labels. Convert the
            // probability gap to cp at the slope of the link around equality.
            if (robust > 0) {
                float r = 4*logisticScale*diff/robust;
                diff /= std::sqrt(1 + r*r);
            }
            deriv = diff * (Cp/logisticScale);
        } else deriv = weight(ex.cp) * err / (Cp * huber(err));
        for (Color c : {White, Black}) {
            auto& y = accum[c];
            auto& outGrad = grad.row[output[c]];
            const auto& weights = w.row[output[c]];
            float d = c == White ? deriv : -deriv;
            for (int j = 0; j < Width; ++j) {
                outGrad[j] += d * y[j] * y[j];
                y[j] = y[j] < 1 ? 2 * d * weights[j] * y[j] : 0;
                grad.row[Bias][j] += y[j];
            }
            for (int i = 0; i < active; ++i) {
                int idx = indices[c][i];
                auto& a = grad.row[idx];
                for (int j = 0; j < Width; ++j) a[j] += y[j];
            }
        }
    }
};

void update(float rate, int step) {
    for (int i = 0; i < Shared; ++i) for (int j = 0; j < Width; ++j)
        grad.row[Shared + i % Squares][j] += grad.row[i][j];
    float correction = std::sqrt(1 - std::pow(0.999, step)) / (1 - std::pow(0.9, step));
    for (int i = 0; i < Rows; ++i) {
        const float lr = rate * correction * (i < Shared ? .28f : i < Output ? 1.f : 2.f);
        const float bound = i < Output ? 1.4f : 4.f;
        const float decay = i < Shared ? .00012f : .000015f;
        for (int j = 0; j < Width; ++j) {
            float g = grad.row[i][j] / Batch;
            auto& m = momentum.row[i][j];
            auto& v = variance.row[i][j];
            m = .9f*m + .1f*g;
            v = .999f*v + .001f*g*g;
            auto& x = w.row[i][j];
            x = std::clamp(x - lr * (m / (std::sqrt(v) + 1e-8f) + decay*x), -bound, bound);
            grad.row[i][j] = 0;
        }
    }
    fold();
}

void save(const char* path) {
    AtomicOutput f(path);
    f << "// Generated by training/network.cpp: " << Width << " channels, " << Regions << " king regions, "
      << Heads << " output heads, castling=" << int(Castling) << ".\n";
    for (int i = 0; i < Rows; ++i) {
        if (i >= Shared && i < Bias) continue;
        f << '{';
        for (int j = 0; j < Width; ++j) {
            float x = w.row[i][j];
            if (i < Shared) x += w.row[Shared + i % Squares][j];
            if (j) f << ',';
            f << std::lround(x * (i < Output ? Clip : Scale));
        }
        f << "},\n";
    }
    f.publish();
}

void initialize(const std::string& path) {
    std::ifstream file(path);
    std::string line;
    for (int i = 0; i < Rows; ++i) {
        if (i >= Shared && i < Bias) continue;
        while (std::getline(file,line) && line.starts_with("//")) {}
        if (!file || line.empty() || line.front() != '{') throw std::runtime_error("invalid initial network");
        const char* at = line.data()+1;
        const char* end = line.data()+line.size();
        for (float& x : w.row[i]) {
            int v;
            auto [ptr,ec] = std::from_chars(at,end,v);
            if (ec != std::errc{} || ptr == end || (*ptr != ',' && *ptr != '}'))
                throw std::runtime_error("invalid initial coefficient");
            x = float(v)/(i < Output ? Clip : Scale);
            at = ptr+1;
        }
        if (at[-1] != '}') throw std::runtime_error("initial network has the wrong width");
    }
    if (file.peek() != EOF) throw std::runtime_error("initial network has extra rows");
    // Separate each piece-square mean from its regional deviations. Their
    // sum reproduces the quantized starting projection before optimization.
    for (int i = 0; i < Squares; ++i) for (int j = 0; j < Width; ++j) {
        float mean = 0;
        for (int region = 0; region < Regions; ++region) mean += w.row[i+region*Squares][j];
        mean /= Regions;
        w.row[Shared+i][j] = mean;
        for (int region = 0; region < Regions; ++region) w.row[i+region*Squares][j] -= mean;
    }
}

void check(const Dataset& data) {
    Stats stats;
    double brier = 0;
    for (const auto& example : data) {
        auto row = example.expand();
        float v = Forward{}.compute(row,example.rights);
        stats.add(row.cp,v);
        if (logisticScale > 0) {
            float d = probability(v)-target(row);
            brier += d*d;
        }
    }
    if (logisticScale > 0) std::cerr << " probability_rmse=" << std::sqrt(brier/data.size());
    stats.print();
}

} // namespace

int main(int argc, char** argv) try {
    std::string initial, checkpoint;
    std::size_t chunk = 0;
    int until = 0, snapshot = 0;
    while (argc >= 3 && std::string_view(argv[1]).starts_with("--")) {
        const auto option = std::string_view(argv[1]);
        if (option == "--init") initial = argv[2];
        else if (option == "--checkpoint") checkpoint = argv[2];
        else if (option == "--rate") learningRate = std::stof(argv[2]);
        else if (option == "--logistic") logisticScale = std::stof(argv[2]);
        else if (option == "--outcome") outcomeWeight = std::stof(argv[2]);
        else if (option == "--robust") robust = std::stof(argv[2]);
        else if (option == "--chunk") chunk = std::stoull(argv[2]);
        else if (option == "--until") until = std::stoi(argv[2]);
        else if (option == "--snapshot") snapshot = std::stoi(argv[2]);
        else throw std::runtime_error("unknown network training option");
        argc -= 2;
        argv += 2;
    }
    if (argc < 5) { std::cerr << "usage: network [--init NET.inc] [--rate LR] [--logistic CP] [--outcome MIX] [--checkpoint FILE] "
                                  "[--robust CP] [--chunk ROWS] [--until EPOCH] [--snapshot INTERVAL] "
                                  "OUTPUT.inc EPOCHS VALID.games TRAIN.games|TRAIN.rows|TRAIN.compact|TRAIN.self ...\n"; return 1; }
    if (learningRate <= 0 || learningRate > .1f || outcomeWeight < 0 || outcomeWeight > 1 || robust < 0 ||
        ((outcomeWeight || robust) && !logisticScale) ||
        (logisticScale && logisticScale < 50)) throw std::runtime_error("invalid learning rate or objective");
    const int epochs = std::stoi(argv[2]);
    if (epochs < 1 || until < 0 || until > epochs || snapshot < 0) throw std::runtime_error("invalid epoch range");
    std::mt19937 rng(777);
    auto valid = collect(argv + 3, 1), train = collect(argv + 4, argc - 4, chunk != 0);
    Chunks chunks(train,chunk,argv+4,argc-4);
    if (valid.empty() || !chunks.size()) throw std::runtime_error("empty input");
    std::cerr << "Training rows=" << chunks.size() << '\n';
    std::normal_distribution<float> normal;
    for (int i = Shared; i < Rows; ++i) for (auto& x : w.row[i])
        x = i == Bias ? .12f : normal(rng) * (i < Output ? .026f : .13f);
    if (!initial.empty()) initialize(initial);
    int step = 0;
    Checkpoint state(checkpoint,"network-2 "+std::to_string(Width)+" "+std::to_string(Regions)+" "+
                      std::to_string(learningRate)+" "+std::to_string(logisticScale)+" "+
                      std::to_string(outcomeWeight)+" "+std::to_string(robust)+" "+std::to_string(chunk)+" "+initial,
                      epochs,chunks.size(),argc-3,argv+3);
    state.restore(step,w,momentum,variance);
    if (state.epoch) std::cerr << "Restored epoch " << state.epoch << '\n';
    if (!until) until = epochs;
    if (state.epoch > until) throw std::runtime_error("checkpoint past requested epoch");
    if (state.epoch == until) save(argv[1]);
    fold();
    std::cerr << "initial";
    check(valid);
    constexpr int group = 8;
    std::vector<int> order(chunk ? 0 : (train.size() + group - 1) / group);
    std::iota(order.begin(), order.end(), 0);
    for (int epoch = 0; epoch < until; ++epoch) {
        auto start = std::chrono::steady_clock::now();
        if (!chunk) std::shuffle(order.begin(), order.end(), rng);
        if (epoch < state.epoch) continue;
        float lr = learningRate * (.08f + .92f * std::pow(.5f + .5f*std::cos(3.14159265f*epoch/epochs), .6f));
        int pending = 0;
        auto process = [&](const Dataset& rows, std::mt19937& shuffle) {
            if (chunk) {
                order.resize((rows.size() + group - 1) / group);
                std::iota(order.begin(), order.end(), 0);
                std::shuffle(order.begin(), order.end(), shuffle);
            }
            Forward network;
            for (auto i : order) {
                int first = i*group;
                for (int j = first; j < std::min(first+group, int(rows.size())); ++j) {
                    network.train(rows[j].expand(),rows[j].rights);
                    if (++pending == Batch) { update(lr, ++step); pending = 0; }
                }
            }
        };
        if (chunk) chunks.epoch(epoch,process); else process(train,rng);
        if (pending) update(lr, ++step);
        std::cerr << "epoch " << epoch + 1 << " (" << std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start).count() << "s)";
        check(valid);
        state.save(epoch+1,step,w,momentum,variance);
        save(argv[1]);
        if (snapshot && !((epoch+1)%snapshot)) save((std::string(argv[1])+"."+std::to_string(epoch+1)).c_str());
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
}
