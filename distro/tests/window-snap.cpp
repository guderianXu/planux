#include "window_snap.h"
#include <cassert>

int main()
{
    assert(!WindowSnap::dragged({0, 0}, {0, 0}));
    assert(!WindowSnap::dragged({1, 3}, {0, 0}));
    assert(WindowSnap::dragged({PlanuxFrame::snapDragThreshold, 0}, {0, 0}));
    const QRect screen(-1601, 0, 1601, 1001);
    const QRect work(-1601, 32, 1601, 901);
    const auto snap = [&](int horizontal, int vertical) {
        return WindowSnap::target({horizontal, vertical}, screen, work);
    };
    const auto left = snap(-1601, 500);
    const auto right = snap(-1, 500);
    assert(!left.maximize && !right.maximize);
    assert(left.frame == QRect(-1601, 32, 800, 901));
    assert(right.frame == QRect(-801, 32, 801, 901));
    assert(left.client(PlanuxFrame::titleHeight) == left.frame.adjusted(0, PlanuxFrame::titleHeight, 0, 0));
    assert(right.client(0) == right.frame);
    assert(!left.client(work.height()).isValid());
    const auto upperLeft = snap(-1601, 0);
    const auto lowerLeft = snap(-1570, 1000);
    const auto upperRight = snap(-1, 59);
    const auto lowerRight = snap(-1, 932);
    assert(upperLeft.frame == QRect(-1601, 32, 800, 450));
    assert(upperRight.frame == QRect(-801, 32, 801, 450));
    assert(lowerLeft.frame == QRect(-1601, 482, 800, 451));
    assert(lowerRight.frame == QRect(-801, 482, 801, 451));
    assert(snap(-800, 0).maximize && snap(-800, 32).frame == work);
    assert(!snap(-800, 1000).frame.isValid());
    assert(!snap(-800, 500).frame.isValid());
    assert(!snap(-1601 + PlanuxFrame::snapEdge, 500).frame.isValid());
    assert(!snap(0, 500).frame.isValid());
    assert(!snap(-1602, 500).frame.isValid());
    assert(!WindowSnap::target({0, 0}, {0, 0, 100, 100}, {}).frame.isValid());
}
