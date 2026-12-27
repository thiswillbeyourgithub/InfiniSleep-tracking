// Host harness for HeartRateFilter. Exists because an octave error on the wrist cannot be summoned
// on demand, while a sequence of readings can be written down.
#include <cstdio>
#include <vector>

#include "components/heartrate/HeartRateFilter.h"

using namespace Pinetime::Controllers;

static int failures = 0;

#define CHECK(cond)                                                                                                                        \
  do {                                                                                                                                     \
    if (!(cond)) {                                                                                                                         \
      printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                                                                             \
      failures++;                                                                                                                          \
    }                                                                                                                                      \
  } while (0)

namespace {
  constexpr uint32_t t0 = 1800000000;
  constexpr uint32_t minute = 60;

  struct Reading {
    uint8_t bpm;
    uint32_t minutes;
  };

  /// Resolves every reading the way the log does, each once the next one is known, the last one
  /// with nothing after it.
  std::vector<uint8_t> Run(const std::vector<Reading>& readings) {
    HeartRateFilter filter;
    std::vector<uint8_t> decided;
    for (size_t i = 0; i < readings.size(); i++) {
      const bool last = i + 1 == readings.size();
      decided.push_back(filter.Resolve(readings[i].bpm,
                                       t0 + readings[i].minutes * minute,
                                       last ? 0 : readings[i + 1].bpm,
                                       last ? 0 : t0 + readings[i + 1].minutes * minute));
    }
    return decided;
  }

  void Expect(const char* what, const std::vector<Reading>& readings, const std::vector<uint8_t>& expected) {
    printf("%s\n", what);
    const auto decided = Run(readings);
    if (decided != expected) {
      printf("  FAIL got");
      for (uint8_t bpm : decided) {
        printf(" %u", bpm);
      }
      printf("\n");
      failures++;
    }
  }
}

int main() {
  Expect("a doubled reading the next one contradicts is folded back",
         {{52, 0}, {52, 5}, {52, 10}, {104, 15}, {53, 20}},
         {52, 52, 52, 52, 53});

  Expect("a rise the next reading confirms is kept",
         {{52, 0}, {52, 5}, {52, 10}, {104, 15}, {100, 20}},
         {52, 52, 52, 104, 100});

  Expect("with nothing after it, a doubled reading is judged on the past alone",
         {{52, 0}, {52, 5}, {52, 10}, {104, 15}},
         {52, 52, 52, 52});

  Expect("after an hour without a reading anything is believable",
         {{52, 0}, {104, 60}},
         {52, 104});

  Expect("the first reading ever has nothing to be checked against",
         {{104, 0}},
         {104});

  Expect("a steady climb is followed, however far it goes",
         {{52, 0}, {60, 5}, {70, 10}, {80, 15}, {90, 20}, {104, 25}, {104, 30}},
         {52, 60, 70, 80, 90, 104, 104});

  Expect("a halved reading is doubled back when the next one says so",
         {{100, 0}, {100, 5}, {50, 10}, {101, 15}},
         {100, 100, 100, 101});

  Expect("and a real fall the next one confirms is kept",
         {{100, 0}, {100, 5}, {50, 10}, {52, 15}},
         {100, 100, 50, 52});

  Expect("a sudden but confirmed rise, as on the stairs, is kept",
         {{60, 0}, {60, 5}, {110, 6}, {112, 11}},
         {60, 60, 110, 112});

  Expect("an octave error at a fast rate is folded too",
         {{200, 0}, {200, 5}, {200, 10}, {100, 15}, {200, 20}},
         {200, 200, 200, 200, 200});

  // Half of 58 is 29, which the history at 30 would otherwise pick, but no heart beats that slowly.
  Expect("no octave outside what a heart beats at is offered",
         {{30, 0}, {30, 5}, {30, 10}, {58, 15}, {31, 20}},
         {30, 30, 30, 58, 31});

  printf("a missing reading stays missing\n");
  {
    HeartRateFilter filter;
    CHECK(filter.Resolve(0, t0, 60, t0 + 5 * minute) == 0);
  }

  printf("a run of causal octave errors does not teach the filter the wrong octave\n");
  {
    HeartRateFilter filter;
    const uint8_t readings[] = {52, 52, 104, 104, 52};
    for (size_t i = 0; i < sizeof(readings) / sizeof(readings[0]); i++) {
      CHECK(filter.Resolve(readings[i], t0 + i * 5 * minute, 0, 0) == 52);
    }
  }

  printf("a clock set back is ignored without teaching the filter\n");
  {
    HeartRateFilter filter;
    CHECK(filter.Resolve(52, t0, 52, t0 + 5 * minute) == 52);
    CHECK(filter.Resolve(104, t0 - minute, 0, 0) == 104);
    CHECK(filter.Resolve(104, t0 + 5 * minute, 52, t0 + 10 * minute) == 52);
    CHECK(filter.Resolve(52, t0 + 10 * minute, 0, 0) == 52);
  }

  printf("reset starts the next reading from a fresh belief\n");
  {
    HeartRateFilter filter;
    filter.Resolve(52, t0, 52, t0 + 5 * minute);
    filter.Resolve(104, t0 + 5 * minute, 104, t0 + 10 * minute);
    filter.Reset();

    HeartRateFilter fresh;
    const uint8_t expected = fresh.Resolve(104, t0 + 10 * minute, 52, t0 + 15 * minute);
    CHECK(filter.Resolve(104, t0 + 10 * minute, 52, t0 + 15 * minute) == expected);
    const uint8_t expectedLast = fresh.Resolve(52, t0 + 15 * minute, 0, 0);
    CHECK(filter.Resolve(52, t0 + 15 * minute, 0, 0) == expectedLast);
  }

  printf("a next reading that is not later is not used as evidence\n");
  {
    HeartRateFilter filter;
    filter.Resolve(52, t0, 52, t0 + 5 * minute);
    filter.Resolve(52, t0 + 5 * minute, 104, t0 + 10 * minute);
    CHECK(filter.Resolve(104, t0 + 10 * minute, 100, t0 + 10 * minute) == 52);
  }
  {
    HeartRateFilter filter;
    filter.Resolve(52, t0, 52, t0 + 5 * minute);
    filter.Resolve(52, t0 + 5 * minute, 104, t0 + 10 * minute);
    CHECK(filter.Resolve(104, t0 + 10 * minute, 100, t0 + 9 * minute) == 52);
  }

  if (failures != 0) {
    printf("%d failure(s)\n", failures);
    return 1;
  }
  printf("all passed\n");
  return 0;
}
