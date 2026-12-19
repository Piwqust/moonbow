// Tests of src/video/PictureMove.h and RefreshRate.h. Included by core_tests.cpp, inside its anonymous
// namespace.

void TestPictureMove() {
    using namespace video;
    const auto same = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    // A 1600x900 picture that fills its area: the spot under the pointer is the same before and after.
    const PictureBox fit{1600, 900, 1600, 900};
    CHECK(!fit.Larger());
    const double x = 400, y = -200;
    const PictureAt in = ZoomPicture({}, 1, x, y, fit);
    CHECK(same(in.zoom, 1) && same((x - in.panX * 3200) / 3200, x / 1600) && same((y - in.panY * 1800) / 1800, y / 900));
    // The edge never comes inside the area, and back at the fitted size the picture is centred again.
    const PictureBox big{3200, 1800, 1600, 900};
    CHECK(big.Larger() && same(PanLimit(3200, 1600), 0.25) && PanLimit(900, 1600) == 0);
    CHECK(same(DragPicture(in, 1e6, -1e6, big).panX, 0.25) && same(DragPicture(in, 1e6, -1e6, big).panY, -0.25));
    CHECK(same(DragPicture({1, 0, 0}, 320, 0, big).panX, 0.1));
    const PictureAt out = ZoomPicture(in, -1, -700, 400, big);
    CHECK(out.zoom == 0 && out.panX == 0 && out.panY == 0);
    CHECK(ZoomPicture({}, 99, 0, 0, fit).zoom == 3 && ZoomPicture({}, -99, 0, 0, fit).zoom == -2);
    // A zoom that glides ends where one step would have, around the same spot, within half a second.
    PictureAt glide;
    double left = 1;
    int steps = 0;
    for (; left != 0 && steps < 1000; ++steps) {
        const double step = GlideStep(left, 1000.0 / 144), k = std::exp2(glide.zoom);
        glide = ZoomPicture(glide, step, x, y, {1600 * k, 900 * k, 1600, 900});
        left -= step;
    }
    CHECK(steps > 20 && steps < 72 && std::abs(glide.zoom - 1) < 1e-9);
    CHECK(std::abs(glide.panX - in.panX) < 1e-9 && std::abs(glide.panY - in.panY) < 1e-9);
    CHECK(GlideStep(-0.5, 1e6) == -0.5 && GlideStep(0.5, 0) == 0);
    // Nothing shown yet: no division by zero.
    CHECK(ZoomPicture({}, 1, 5, 5, {}).panX == 0 && DragPicture({}, 5, 5, {}).panY == 0);

    // 360°: a drag over the whole height turns by the field of view, up and down stop at the poles.
    const Look l = DragLook({0, 0, 1.0}, -900, 0, 900);
    CHECK(same(l.yaw, 1.0) && l.pitch == 0);
    CHECK(DragLook({}, 0, 1e6, 900).pitch < 1.571 && DragLook({}, 0, 1e6, 900).pitch > 1.570);
    CHECK(std::abs(DragLook({3.1, 0, 1.0}, -900, 0, 900).yaw) < 3.1416);  // round and round
    CHECK(DragLook({}, 10, 10, 0).yaw == 0);
    CHECK(ZoomLook({}, 9).fov == 0.35 && ZoomLook({}, -9).fov == 2.1);
}

void TestRefreshRate() {
    using video::PickRate;
    const std::vector<int> tv = {23, 24, 25, 50, 59, 60, 100, 119, 120};
    const double film = 24000 / 1001.0;
    CHECK(PickRate(tv, 60, film) == 119);  // the exact family first, then the highest
    CHECK(PickRate(tv, 60, 24) == 120);
    CHECK(PickRate(tv, 60, 25) == 100);
    CHECK(PickRate(tv, 120, film) == 0 && PickRate(tv, 60, 30000 / 1001.0) == 0);  // even enough already
    CHECK(PickRate({23, 24, 60}, 60, film) == 23);
    CHECK(PickRate({24, 60}, 60, film) == 24);  // only the near one is there
    CHECK(PickRate({60}, 60, 25) == 0 && PickRate({}, 60, 25) == 0);
    CHECK(PickRate(tv, 60, 0) == 0 && PickRate(tv, 60, 1000) == 0 && PickRate(tv, 60, NAN) == 0);
}
