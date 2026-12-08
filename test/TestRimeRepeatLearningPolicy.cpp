#include <rime/algo/repeat_learning.h>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

using rime::algo::RepeatLearning;

static void expect(double got, double want) {
  if (std::abs(got - want) > 1e-10) {
    std::cerr << "expected " << want << ", got " << got << '\n';
    std::abort();
  }
}

int main() {
  RepeatLearning b;
  for (double x : {1., .8, .6, .4, .4})
    expect(b.Observe("left", 1), x);
  auto c = b;
  c.Observe("", 4);
  expect(c.Observe("left", 1), .8);
  c = b;
  c.Observe("", 8);
  expect(c.Observe("left", 1), 1.);
  c = b;
  c.Observe("", 2);
  expect(c.Observe("left", 1), .6);
  c = b;
  c.Observe("right", 1);
  expect(c.Observe("left", 1), .5);
  c = b;
  c.Observe("", 0);
  expect(c.Observe("left", 1), .4);
  c = b;
  c.Clear();
  expect(c.Observe("left", 1), 1.);
  c = b;
  expect(c.Observe("left-other-code", 1), 1.);
  assert(RepeatLearning::Count(u8"字←🙂") == 3);
  for (int j = 0; j < 40; j++)
    expect(b.Observe(std::to_string(j), 1), 1.);
  expect(b.Observe("left", 1), 1.);
  c.Clear();
  for (int j = 0; j < 10; j++) {
    expect(c.Observe("left", 1), 1.);
    c.Observe("", 4);
  }
  std::cout << "repeat policy: burst, partial/full refill, input length, other "
               "code, reset, and long trace all pass\n";
}
