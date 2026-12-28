// ESP8266 SDK reset codes from user_interface.h
enum { REASON_EXCEPTION_RST = 2, REASON_SOFT_WDT_RST = 3, REASON_SOFT_RESTART = 4 };
#include "../u2_guard.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

// The same rising/falling edges and delayed callback as in pc-power.yaml.
struct Trace {
  U2Guard guard{};
  bool command;
  unsigned changes{0};

  void pulse(uint32_t start, uint32_t width = 198, uint32_t delay = 50) {
    guard.pressed(start);
    if (guard.released(start + width, command) &&
        guard.confirm(start + width + delay, command, command)) {
      command = !command;
      ++changes;
    }
  }
};

int main(int argc, char **argv) {
  for (unsigned reason = 0; reason < 10; ++reason) {
    assert(!resume_high(reason, 0));
    assert(!resume_high(reason, U2_HIGH_MARKER ^ 1));
    assert(resume_high(reason, U2_HIGH_MARKER) == (reason >= 2 && reason <= 4));
  }
  for (int initial = 0; initial <= 1; ++initial) {
    for (unsigned width = 0; width <= 5000; ++width) {
      Trace t{{}, bool(initial)};
      t.pulse(0, width);
      assert(!t.changes);
    }
    for (unsigned ms = 1; ms < 800; ++ms) {
      Trace width{{}, bool(initial)}, gap{{}, bool(initial)};
      for (unsigned i = 0; i < 6; ++i) {
        width.pulse(i * (ms + 198), ms);
        gap.pulse(i * (ms + 198));
      }
      const unsigned expected = ms >= 160 && ms <= 240;
      assert(width.changes == expected && gap.changes == expected);
    }
    Trace t{{}, bool(initial)};
    uint32_t start = UINT32_MAX - 100;
    for (unsigned i = 1; i <= 100; ++i, start += 396) {
      t.pulse(start);
      assert(t.changes == unsigned(i >= (initial ? 3 : 2)));
    }
    t.guard = U2Guard{};
    t.pulse(start);
    assert(t.changes == 1);
  }
  Trace t{{}, true};
  t.pulse(0);
  t.pulse(396);
  assert(t.changes == 0);
  t.guard.pressed(792);
  assert(t.guard.released(990, true));
  assert(!t.guard.confirm(1040, true, false));
  assert(!t.guard.confirm(1039, true, true));
  assert(!t.guard.confirm(1131, true, true));
  t.guard.pressed(1188);
  assert(!t.guard.confirm(1238, true, true));
  puts("PASS single pulses, timing, lockout, wrap, cancelled and stale confirmation");

  if (argc == 2) {
    FILE *f = fopen(argv[1], "r");
    assert(f);
    char line[512];
    unsigned runs = 0, edges = 0, start_ms = 0;
    Trace replay{{}, false};
    unsigned last = 0;
    while (fgets(line, sizeof line, f)) {
      // Host PRESS timestamps can precede buffered edges. Split on device time.
      const char *p = strstr(line, " t=");
      if (!p) continue;
      unsigned now, pin;
      assert(sscanf(p, " t=%u pin0=%u", &now, &pin) == 2);
      if (edges && now - last >= 4000) {
        assert(replay.changes == 1 && replay.command);
        ++runs;
        replay = Trace{{}, false};
      }
      last = now;
      ++edges;
      if (!pin) {
        start_ms = now;
        replay.guard.pressed(now);
      } else if (replay.guard.released(now, replay.command) &&
                 replay.guard.confirm(now + 50, replay.command, replay.command)) {
        printf("Trace %u: confirmed at %u ms (last LOW %u ms)\n", runs+1, now+50, now-start_ms);
        replay.command = !replay.command;
        ++replay.changes;
      }
    }
    fclose(f);
    assert(runs == 2 && replay.changes == 1 && replay.command && edges == 95);
    puts("PASS recorded GPIO0 bursts, one LOW to HIGH per burst");
  }
}
