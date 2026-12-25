// Text API contracts that need no font file.
//
//  (c) A Canvas with no text path asserts in Debug (death test via fork) and the
//      message names the two ways out.
//  (d) The renamed APIs still compile and work through their [[deprecated]]
//      aliases; the warnings are suppressed locally on purpose.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#define TEXT_API_HAVE_FORK 1
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "canvas.hh"
#include "text_compat.hh"
#include "renderer.hh"
#include "text_atlas.hh"
#include "text_font.hh"
#include "fixed_font.hh"
#include "text_canvas.hh"

using vce_test::FixedFont;

#if defined(__GNUC__) || defined(__clang__)
#define SUPPRESS_DEPRECATED_BEGIN \
    _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wdeprecated-declarations\"")
#define SUPPRESS_DEPRECATED_END _Pragma("GCC diagnostic pop")
#elif defined(_MSC_VER)
#define SUPPRESS_DEPRECATED_BEGIN __pragma(warning(push)) __pragma(warning(disable : 4996))
#define SUPPRESS_DEPRECATED_END __pragma(warning(pop))
#else
#define SUPPRESS_DEPRECATED_BEGIN
#define SUPPRESS_DEPRECATED_END
#endif

#if defined(TEXT_API_HAVE_FORK)
// Runs `body` in a child with stderr piped back. Returns true when the child was
// killed by SIGABRT; `err` receives what it wrote.
template <class F>
static bool diesWithAbort(F body, std::string& err) {
    int fds[2];
    if (pipe(fds) != 0) return false;
    const pid_t pid = fork();
    if (pid == 0) {
        dup2(fds[1], 2);
        close(fds[0]); close(fds[1]);
        body();
        _exit(0);                       // survived: the test fails
    }
    close(fds[1]);
    char buf[512];
    ssize_t n;
    err.clear();
    while ((n = read(fds[0], buf, sizeof buf)) > 0) err.append(buf, (size_t)n);
    close(fds[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    return WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
}
#endif

int main() {
    const Color ink{ 1, 1, 1, 1 };

    // ── (c) no font: Debug asserts ──────────────────────────────────────────
#if defined(TEXT_API_HAVE_FORK)
    {
        std::string err;
        const bool died = diesWithAbort([&] {
            std::vector<float> out;
            Canvas c(out, 200, 100, 0, 0, 0, 0);
            TextCanvas::of(c).text("hello", 0, 0, 20, ink);        // no text path set
        }, err);
        assert(died);
        assert(err.find("no font set: call TextCanvas::useTextAtlas (Sharp) or "
                        "TextCanvas::useExactText (offline)") != std::string::npos);

        // Same for the other emitters that draw text.
        assert(diesWithAbort([&] {
            std::vector<float> out;
            Canvas c(out, 200, 100, 0, 0, 0, 0);
            TextCanvas::of(c).button(0, 0, 100, 40, "ok", ink, ink);
        }, err));

        // Exact is never the implicit default: an atlas-only or empty Canvas
        // does not silently start emitting curve records for text.
        assert(diesWithAbort([&] {
            std::vector<float> out;
            Canvas c(out, 200, 100, 0, 0, 0, 0);
            TextCanvas::of(c).textTransformed("hello", 0, 0, 20, 0.5f, ink);
        }, err));
    }
    {
        // Measuring is not fatal: it logs and returns 0.
        std::vector<float> out;
        Canvas c(out, 200, 100, 0, 0, 0, 0);
        assert(TextCanvas::of(c).textWidth("hello", 20.0f) == 0.0f);
    }
#else
    std::printf("text_api_test: no fork on this platform, death test skipped\n");
#endif

    // With a text path set the same call is fine and draws through it.
    {
        FixedFont font;
        std::vector<float> out, quads;
        Canvas c(out, 200, 100, 0, 0, 0, 0);
        TextCanvas::of(c).useTextAtlas(&font, &quads);
        assert(TextCanvas::of(c).textAtlas() == &font);
        TextCanvas::of(c).text("hello", 0, 0, 20, ink);
        assert(TextCanvas::of(c).textWidth("hello", 20.0f) == 50.0f);   // 5 * size/2
        assert(out.empty());                            // nothing went to the curve path
    }

    // ── (d) what is left of the migration aliases ───────────────────────────
    // (useMsdf / msdfFont / quadMsdfRect were removed with the MTSDF path on
    // 2026-12-23; the current names are exercised in the blocks above.)
    SUPPRESS_DEPRECATED_BEGIN
    {
        FixedFont font;
        std::vector<float> out, quads;
        Canvas c(out, 200, 100, 0, 0, 0, 0);
        TextCanvas::of(c).useTextAtlas(&font, &quads);
        assert(TextCanvas::of(c).textAtlas() == &font);
        assert(TextCanvas::of(c).textWidth("abcd", 10.0f) == 20.0f);
        TextCanvas::of(c).quadAtlasRect(0, 0, 10, 10, ink);

        // The old 8-argument constructor still builds (Font* must be null).
        std::vector<float> out2;
        Canvas old(out2, 200, 100, static_cast<const Font*>(nullptr), 0, 0, 0, 0);
        assert(old.w() == 200.0f);

        // The atlas upload is a free function of vk_canvas_text now (it needs
        // a device to call, so check the symbol and its signature only).
        void (*newName)(Renderer&, const TextFont&) = &vce::uploadTextAtlas;
        assert(newName != nullptr);
    }
    SUPPRESS_DEPRECATED_END

    // text_compat.hh: textOf(canvas) is THE TextCanvas of that canvas, and a
    // copied Canvas starts with none (its state must not alias the original's).
    {
        std::vector<float> out, out2;
        FixedFont font;
        std::vector<float> quads;
        Canvas c(out, 200, 100, 0, 0, 0, 0);
        assert(&textOf(c) == &TextCanvas::of(c));
        textOf(c).useTextAtlas(&font, &quads);
        assert(TextCanvas::of(c).textAtlas() == &font);
        Canvas copy(c);
        assert(&textOf(copy) != &textOf(c));
        assert(textOf(copy).textAtlas() == nullptr);
        (void)out2;
    }

    std::printf("text_api_test: ok\n");
    return 0;
}
