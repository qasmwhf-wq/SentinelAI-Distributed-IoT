#pragma once

#include <cmath>
#include "model_weights.h"

namespace sentinel_ai {

inline int predict(const float input[INPUT_SIZE]) {

  float z[INPUT_SIZE];
  float h1[HIDDEN1_SIZE];
  float h2[HIDDEN2_SIZE];
  float scores[OUTPUT_SIZE];

  // 1. Standardization
  for (int i = 0; i < INPUT_SIZE; ++i) {
    z[i] = (input[i] - INPUT_MEAN[i])
           / INPUT_SCALE[i];

    if (!std::isfinite(z[i])) return -1;
  }

  // 2. First hidden layer + ReLU
  for (int j = 0; j < HIDDEN1_SIZE; ++j) {

    float sum = B1[j];

    for (int i = 0; i < INPUT_SIZE; ++i) {
      sum += z[i] * W1[i][j];
    }

    if (!std::isfinite(sum)) return -1;

    h1[j] = sum > 0.0f ? sum : 0.0f;
  }

  // 3. Second hidden layer + ReLU
  for (int j = 0; j < HIDDEN2_SIZE; ++j) {

    float sum = B2[j];

    for (int i = 0; i < HIDDEN1_SIZE; ++i) {
      sum += h1[i] * W2[i][j];
    }

    if (!std::isfinite(sum)) return -1;

    h2[j] = sum > 0.0f ? sum : 0.0f;
  }

  // 4. Calculate output scores
  for (int j = 0; j < OUTPUT_SIZE; ++j) {

    float sum = B3[j];

    for (int i = 0; i < HIDDEN2_SIZE; ++i) {
      sum += h2[i] * W3[i][j];
    }

    if (!std::isfinite(sum)) return -1;

    scores[j] = sum;
  }

  // 5. Argmax classification
  int best = 0;

  for (int j = 1; j < OUTPUT_SIZE; ++j) {
    if (scores[j] > scores[best]) {
      best = j;
    }
  }

  return best;
}

}
