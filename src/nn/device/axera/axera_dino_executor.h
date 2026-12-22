#pragma once

#ifdef COSMO_NN_USE_AXERA_BACKEND
#include <memory>
#include <string>
#include <vector>

#include "nn/device/axera/axera_dino_contract.h"

namespace cosmo::nn::axera::dino {
// The owning AxeraNetNode serializes calls and holds the shared engine lease.
// Model bytes are validated and read from a pinned directory by the caller.
class Executor {
public:
    Executor();
    ~Executor();
    Executor(const Executor&)            = delete;
    Executor& operator=(const Executor&) = delete;
    void Append(const std::string& stage, std::vector<char> model);
    int Finalize();
    void Run(const Inputs& inputs, float* logits, float* boxes);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cosmo::nn::axera::dino
#endif
