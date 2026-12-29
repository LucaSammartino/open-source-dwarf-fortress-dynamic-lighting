#include "worker.h"
#include "render_view.h"
#include "workshop.h"
#include "render_cleanup.h"

#include <cstdlib>
#include <cstdio>
#include <functional>

using namespace std::chrono_literals;

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static compose::Job make_job(int revision) {
    compose::Job j{};
    j.w = j.h = 9;
    j.epoch = 3;
    j.input_revision = revision;
    j.cells.resize(81);
    j.cells[40].emitter = light::torch(5);
    j.glowing = true;
    j.bounce_strength = 0.5f;
    return j;
}

static void check_marker() {
    namespace fs = std::filesystem;
    const auto dir = fs::path("marker-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    const auto marker = dir / "source.txt";
    CHECK(workshop::can_autostart(marker));
    std::ofstream(marker) << "";
    CHECK(!workshop::can_autostart(marker));
    std::ofstream(marker) << dir.string() << '\n';
    CHECK(!workshop::can_autostart(marker));
    std::ofstream(dir / "info.txt") << "[ID:another_mod]\n";
    CHECK(!workshop::can_autostart(marker));
    std::ofstream(dir / "info.txt") << "[ID:df_lighting_fixtures]\n[NUMERIC_VERSION:4]\n";
    CHECK(workshop::can_autostart(marker));
    fs::remove(dir / "info.txt");
    fs::remove(marker);
    fs::remove(dir);
}

static void check_padded_job() {
    auto input = make_job(0);
    input.w = 5;
    input.h = 4;
    input.pad = 2;
    input.cells.resize(9 * 8);
    input.cells[20].hidden = true;
    input.cells[51].opaque = true;
    CHECK(input.inner_size() == 20 && input.inner_cell(0, 0).hidden && input.inner_cell(4, 3).opaque);
    input.openings.below.emplace_back(72, char{1});
    input.levels[-1].resize(72);
    input.levels[-1][30].emitter = light::torch(5);
    compose::Cache cache;
    auto job = input;
    const auto first = compose::run(job, cache);
    CHECK(first->rock.front() && first->rock.back() && first->light[6].r >= vertical::KEEP);
    CHECK(first->glow.animated());
    CHECK(first->glow.bounce.size() == input.inner_size());
    job = input;
    job.faint = {{0, 0, glows::METAL}, {2, 2, glows::GHOST}};
    const auto reused = compose::run(job, cache);
    CHECK(*first == *reused);
    input.cells[40].emitter = {};
    const auto changed = compose::run(input, cache);
    CHECK(!changed->glow.lights.empty() && !changed->glow.animated());
    CHECK(changed->light[12].r < first->light[12].r);
}

static void check_outside_light() {
    for (const bool bouncing : {false, true}) {
        auto job = make_job(0);
        job.ambient = {0.25f, 0.25f, 0.25f};
        job.glowing = bouncing;
        compose::Cache cache;
        auto input = job;
        CHECK(compose::run(input, cache)->outside == job.ambient);
        // Night sky on a corner tile and on one beside the lamp.
        for (const int i : {0, 41}) {
            job.cells[i].sky = true;
            job.cells[i].sky_color = {0.1f, 0.2f, 0.4f};
        }
        const auto s = compose::run(job, cache);
        CHECK((s->outside == light::Rgb{0.1f, 0.2f, 0.4f}));
        CHECK(s->light[0] == s->outside && s->light[41].r > s->outside.r);
    }
}

static void check_deferred_zoom() {
    // DF built a 107x60 picture at 24 px/tile. Input advances the camera and
    // publishes new lighting before the renderer draws that picture.
    auto first = std::make_shared<compose::Snapshot>();
    first->x0 = -18;
    first->y0 = 28;
    overlay::Frame camera{-9, 37, 171, first};
    const auto pending = camera;
    first.reset();
    camera = {-36, 22, 171, std::make_shared<compose::Snapshot>()};

    const auto view = pending.clip(107, 60, 0, 0, 106, 59, 6, 6, 96);
    CHECK(view.world_x == -9 && view.world_y == 37 && view.world_z == 171);
    CHECK(view.pixel_x(0) == 222 && view.pixel_y(40) == 78);
    CHECK(pending.lighting && pending.lighting != camera.lighting);
    CHECK(view.world_x - pending.lighting->x0 == 9 && view.world_y - pending.lighting->y0 == 9);
}

static void check_local_mist() {
    compose::Cache cache;
    auto job = make_job(0);
    job.mist.resize(job.inner_size());
    job.mist[1] = 180;
    job.mist[2] = 255;
    job.cells[2].hidden = true;
    job.weather = {sky::WeatherKind::Cloudy, 0.9f};
    job.atmosphere = false; // local mist can appear underground with clouds off
    const auto s = compose::run(job, cache);
    CHECK(s->atmosphere && s->atmosphere->fog_active() && !s->atmosphere->clouds_active());
    CHECK(s->atmosphere->mist[1] == 180 && s->atmosphere->mist[2] == 0);
    job = make_job(1);
    CHECK(!compose::run(job, cache)->atmosphere);
}

static void check_dwarves() {
    for (const bool bouncing : {false, true}) {
        compose::Cache cache;
        compose::Job job{};
        job.w = 20;
        job.h = 8;
        job.epoch = 7;
        job.ambient = light::ambient_color(0.25f);
        job.glowing = true;
        job.bounce_strength = bouncing ? 0.5f : 0.0f;
        job.cells.resize(job.inner_size());
        job.cells[2 * job.w + 2].emitter = light::torch(7); // lit on left
        // One dwarf beside the torch (4, 2) and one in darkness (16, 4).
        const auto tile = [&](int x, int y) { return static_cast<std::size_t>(y * job.w + x); };
        job.dwarves = {{tile(4, 2), false}, {tile(16, 4), false}};

        auto run1 = job;
        const auto s1 = compose::run(run1, cache);
        CHECK(s1->light[tile(16, 4)].r > 0.5f);
        CHECK(s1->light[tile(14, 4)].r > job.ambient.r); // dim warm pool reaches neighbours
        CHECK(s1->glow.lights.size() == 2); // torch + 1 dark dwarf (near-torch dwarf skipped)

        // Move the dark dwarf: bounce cache stays valid while light & glow follow.
        const auto prev_bounce = s1->glow.bounce;
        auto run2 = job;
        run2.dwarves = {{tile(4, 2), false}, {tile(17, 4), false}};
        const auto s2 = compose::run(run2, cache);
        CHECK(s2->light[tile(17, 4)].r > 0.5f && s2->glow.lights.size() == 2);
        CHECK(s2->glow.lights[1].x != s1->glow.lights[1].x);
        CHECK(s2->glow.bounce == prev_bounce);

        // Vertical light from above suppresses a dwarf directly under the opening.
        auto run3 = job;
        run3.cells[tile(2, 2)].emitter = {};
        run3.openings.above.emplace_back(job.inner_size(), char{0});
        run3.openings.above[0][tile(16, 4)] = 1;
        run3.levels[1].resize(job.inner_size());
        run3.levels[1][tile(16, 4)].emitter = light::torch(7);
        run3.dwarves = {{tile(16, 4), false}};
        const auto s3 = compose::run(run3, cache);
        CHECK(s3->glow.lights.size() == 1 && s3->glow.lights[0].steady &&
              s3->glow.lights[0].radius != 4.0f);
    }
}

int main() {
    check_dwarves();
    check_local_mist();
    check_deferred_zoom();
    check_outside_light();
    check_padded_job();
    check_marker();
    int resets = 0;
    CHECK(!overlay::try_draw([] { throw std::bad_alloc(); }, [&] { ++resets; }));
    CHECK(overlay::try_draw([] {}, [&] { ++resets; }));
    CHECK(resets == 1);

    overlay::Cleanup cleanup;
    std::vector<std::function<void()>> queue;
    int calls = 0;
    for (int i = 0; i < 2; ++i)
        cleanup.enqueue([&](auto fn) { queue.emplace_back(fn); }, [&] { ++calls; });
    for (auto &fn : queue)
        fn();
    CHECK(calls == 2 && !cleanup.wait(0ms));
    queue.pop_back();
    CHECK(!cleanup.drained());
    queue.clear();
    CHECK(cleanup.wait(0ms));

    int removals = 0;
    for (int i = 0; i < 3; ++i) {
        cleanup.restart();
        cleanup.enqueue([&](auto fn) { queue.emplace_back(fn); },
                        [&, id = cleanup.current()] {
                            cleanup.remove_if_current(id, [&] { ++removals; });
                        });
    }
    queue.back()();
    queue.pop_back();
    CHECK(removals == 1 && !cleanup.drained());
    for (auto &fn : queue)
        fn();
    queue.clear();
    CHECK(removals == 1 && cleanup.drained());

    compose::Worker worker;
    CHECK(!worker.take() && !worker.wait(1, 0ms));
    for (int i = 0; i < 100; ++i)
        worker.submit(make_job(i));
    CHECK(worker.wait(100, 5s));
    const auto first = worker.take();
    CHECK(first && first->compose_ms >= 0);
    CHECK(first && first->epoch == 3 && first->input_revision == 99);
    CHECK(first->snapshot && first->snapshot->light[40].r == 1 && !worker.take());

    auto bad = make_job(100);
    bad.openings.above.emplace_back(81, char{1}); // absent level triggers map::at
    auto id = worker.submit(std::move(bad));
    CHECK(worker.wait(id, 5s));
    auto failed = worker.take();
    CHECK(failed && failed->input_revision == 100 && !failed->snapshot);

    auto fresh = make_job(101);
    fresh.epoch = 4;
    fresh.cells[40].emitter = {};
    id = worker.submit(std::move(fresh));
    CHECK(worker.wait(id, 5s));
    auto next = worker.take();
    CHECK(next && next->epoch == 4 && next->snapshot && next->snapshot->light[40].r == 0);
    CHECK(first->snapshot->light[40].r == 1);
    for (int i = 0; i < 20; ++i) {
        compose::Worker temporary;
        temporary.submit(make_job(i)); // join with work outstanding
    }
    std::puts("worker and callback lifetime tests passed");
}
