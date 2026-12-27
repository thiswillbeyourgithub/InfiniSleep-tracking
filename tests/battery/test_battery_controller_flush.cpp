#include "controller_fixture.h"

using namespace BatteryControllerTest;

namespace {
  constexpr const char* temporaryCurvePath = "/battery_curve.tmp";

  void openFailureRemainsDirtyAndCanBeRetried() {
    printf("an open failure leaves the learned curve dirty for a later awake pass\n");
    FS fs;
    Fixture fixture(fs);
    MakeDirtyTermination(fixture);
    CHECK(fixture.battery.IsDirty());

    fs.failOpenCall = fs.openCalls;
    fixture.battery.Flush();
    CHECK(fixture.battery.IsDirty());

    fs.failOpenCall = -1;
    if (fixture.battery.IsDirty()) {
      fixture.battery.Flush();
    }
    CHECK(!fixture.battery.IsDirty());
    CHECK(fs.files.find(curvePath) != fs.files.end());
    CHECK(fs.files.find(temporaryCurvePath) == fs.files.end());
  }

  enum class Failure { Write, ShortWrite, Close, Rename };

  void failedReplacementPreservesThePreviousFileAndRetries(Failure failure) {
    FS fs;
    SaveTermination(fs);
    const auto previous = fs.files[curvePath];

    Fixture fixture(fs);
    MakeDirtyTermination(fixture, higherTerminationRaw);
    CHECK(fixture.battery.IsDirty());

    switch (failure) {
      case Failure::Write:
        printf("a failed write preserves the old file and can be retried\n");
        fs.failWriteCall = fs.writeCalls;
        break;
      case Failure::ShortWrite:
        printf("a short write preserves the old file and can be retried\n");
        fs.shortWriteCall = fs.writeCalls;
        fs.shortWriteSize = 7;
        break;
      case Failure::Close:
        printf("a close failure preserves the old file and can be retried\n");
        fs.failCloseCall = fs.closeCalls;
        break;
      case Failure::Rename:
        printf("a rename failure preserves the old file and can be retried\n");
        fs.failRename = true;
        break;
    }

    fixture.battery.Flush();
    CHECK(fixture.battery.IsDirty());
    CHECK(fs.files[curvePath] == previous);
    CHECK(fs.files.find(temporaryCurvePath) == fs.files.end());

    fs.failWriteCall = -1;
    fs.shortWriteCall = -1;
    fs.failCloseCall = -1;
    fs.failRename = false;
    if (fixture.battery.IsDirty()) {
      fixture.battery.Flush();
    }
    CHECK(!fixture.battery.IsDirty());
    CHECK(fs.files[curvePath] != previous);
    CHECK(fs.files.find(temporaryCurvePath) == fs.files.end());
  }
}

int main() {
  printf("battery controller flush\n");
  openFailureRemainsDirtyAndCanBeRetried();
  failedReplacementPreservesThePreviousFileAndRetries(Failure::Write);
  failedReplacementPreservesThePreviousFileAndRetries(Failure::ShortWrite);
  failedReplacementPreservesThePreviousFileAndRetries(Failure::Close);
  failedReplacementPreservesThePreviousFileAndRetries(Failure::Rename);
  return FinishTests();
}
