#include <string>
#include <vector>
#include <deque>
#include <iostream>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstring>
#include <csignal>
#include <cstdlib>
#include <algorithm>

#ifdef _WIN32
  #include <windows.h>
  #include <conio.h>
#else
  #include <termios.h>
  #include <unistd.h>
#endif


struct Interlude { std::string fact; std::string line; };

static const std::vector<Interlude> INTERLUDES = {
    { "A photon can spend 100,000 years escaping the Sun.",
      "Then eight minutes to reach you. Worth the wait." },

    { "Some stars you can see tonight burned out long ago.",
      "Light outlasts the thing that made it." },

    { "You see everything a fraction of a second late.",
      "Even across a room, I'm seeing you as you were." },

    { "Light takes the fastest path, not the shortest one.",
      "It'll go the long way if the long way is quicker." },

    { "Magenta has no wavelength. Your brain invents it.",
      "Some things are real because someone's looking." },

    { "The sky is blue because blue scatters the most.",
      "Sunsets are red for the same reason, just later." },

    { "Fireflies make light with almost no wasted heat.",
      "The brightest things are rarely the loudest." }
};

// The final screen. Up to ~9 lines, ~44 characters each.
static const std::vector<std::string> FINAL_MESSAGE = {
    "",
    "Every mirror in here bends toward one place.",
    "It took eight rooms to draw the shape.",
    "",
    "You worked it out faster than I ever did.",
    "You were always where the light was going.",
    ""
};

// Your name at the bottom of the final screen.
static const std::string SIGN_OFF = "- Anhad";

// =====================================================================
//  Terminal plumbing
// =====================================================================

enum Key { K_NONE = 0, K_UP, K_DOWN, K_LEFT, K_RIGHT,
           K_SPACE, K_ENTER, K_RESET, K_HINT, K_QUIT };

#ifndef _WIN32
static termios g_saved_termios;
static bool    g_raw_active = false;
#endif

static void term_restore() {
#ifndef _WIN32
    if (g_raw_active) {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_saved_termios);
        g_raw_active = false;
    }
#endif
    std::cout << "\033[?25h\033[0m\033[?1049l";
    std::cout.flush();
}

static void on_signal(int) { term_restore(); std::_Exit(0); }

static void term_init() {
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(h, &mode);
    SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    SetConsoleOutputCP(CP_UTF8);
#else
    tcgetattr(STDIN_FILENO, &g_saved_termios);
    termios raw = g_saved_termios;
    raw.c_lflag &= ~(ICANON | ECHO);
    raw.c_cc[VMIN]  = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    g_raw_active = true;
#endif
    std::signal(SIGINT,  on_signal);
    std::signal(SIGTERM, on_signal);
    std::atexit(term_restore);
    std::cout << "\033[?1049h\033[?25l\033[2J";
    std::cout.flush();
}

static Key key_poll() {
#ifdef _WIN32
    if (!_kbhit()) return K_NONE;
    int c = _getch();
    if (c == 0 || c == 224) {
        switch (_getch()) {
            case 72: return K_UP;
            case 80: return K_DOWN;
            case 75: return K_LEFT;
            case 77: return K_RIGHT;
        }
        return K_NONE;
    }
#else
    unsigned char ch;
    if (read(STDIN_FILENO, &ch, 1) != 1) return K_NONE;
    int c = ch;
    if (c == 27) {                       // arrow keys arrive as ESC [ A/B/C/D
        unsigned char b = 0, d = 0;
        for (int i = 0; i < 8 && b == 0; ++i)
            if (read(STDIN_FILENO, &b, 1) != 1)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (b != '[') return K_NONE;
        for (int i = 0; i < 8 && d == 0; ++i)
            if (read(STDIN_FILENO, &d, 1) != 1)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        switch (d) {
            case 'A': return K_UP;
            case 'B': return K_DOWN;
            case 'C': return K_RIGHT;
            case 'D': return K_LEFT;
        }
        return K_NONE;
    }
#endif
    switch (c) {
        case 'w': case 'W': return K_UP;
        case 's': case 'S': return K_DOWN;
        case 'a': case 'A': return K_LEFT;
        case 'd': case 'D': return K_RIGHT;
        case ' ':             return K_SPACE;
        case '\r': case '\n': return K_ENTER;
        case 'r': case 'R': return K_RESET;
        case 'h': case 'H': return K_HINT;
        case 'q': case 'Q': return K_QUIT;
    }
    return K_NONE;
}

// =====================================================================
//  Colour
// =====================================================================

static std::string fg(int c) { return "\033[38;5;" + std::to_string(c) + "m"; }
static const std::string RESET = "\033[0m";
static const std::string BOLD  = "\033[1m";
static const std::string INV   = "\033[7m";

// Colour is a bitmask: 1 red, 2 green, 4 blue. 7 = white.
static int beam_colour(int mask, bool bright) {
    static const int dim[8] = { 238, 124,  28, 136,  25,  90,  30, 250 };
    static const int lit[8] = { 238, 203,  84, 227,  75, 213, 122, 231 };
    mask &= 7;
    return bright ? lit[mask] : dim[mask];
}

// =====================================================================
//  Level format
//
//  .  empty          #  wall
//  >  <  ^  v        lamp, emits white light that way
//  /  \              mirror  - SHE CAN FLIP THESE (drawn bright)
//  {  }              mirror  - fixed, drawn dim, cannot be flipped
//                      ( {  behaves as /   and   }  behaves as \ )
//  P  prism          splits WHITE light three ways:
//                      turns left  -> red
//                      straighton  -> green
//                      turns right -> blue
//                    coloured light passes straight through
//  O R G B           target wanting white / red / green / blue
// =====================================================================

struct Level {
    std::string title;
    std::string hint;
    std::vector<std::string> rows;
};

static const std::vector<Level> LEVELS = {
{
 "First Light",
 "Move onto the mirror and press SPACE to flip it.",
 {
  "#####################",
  "#...................#",
  "#...................#",
  "#.>.........../.....#",
  "#...................#",
  "#...................#",
  "#...................#",
  "#.............O.....#",
  "#...................#",
  "#...................#",
  "#...................#",
  "#...................#",
  "#####################"
 }
},
{
 "Two Turns",
 "Across the top, down the side, then back along the bottom.",
 {
  "#####################",
  "#...................#",
  "#.>............./...#",
  "#...................#",
  "#...................#",
  "#.....#####.........#",
  "#...................#",
  "#...................#",
  "#...................#",
  "#.....O.........\\...#",
  "#...................#",
  "#...................#",
  "#####################"
 }
},
{
 "The Long Way Round",
 "One big loop. The light has to cross its own path.",
 {
  "#####################",
  "#...................#",
  "#..\\........O.......#",
  "#...................#",
  "#...................#",
  "#.>............../..#",
  "#...................#",
  "#.......#####.......#",
  "#...................#",
  "#...................#",
  "#../.............\\..#",
  "#...................#",
  "#####################"
 }
},
{
 "Prism",
 "Green already knows where it's going. Red turns up, blue turns down.",
 {
  "#####################",
  "#...................#",
  "#......\\....../.....#",
  "#...................#",
  "#.............R.....#",
  "#...................#",
  "#.>....P........G...#",
  "#...................#",
  "#...................#",
  "#...................#",
  "#....../....B.......#",
  "#...................#",
  "#####################"
 }
},
{
 "Facets",
 "Most of these are fixed. Only three of them move.",
 {
  "#####################",
  "#...................#",
  "#........\\.}........#",
  "#.......{{.}}.......#",
  "#......\\{...}}......#",
  "#.....{{.....}}.....#",
  "#.....^.............#",
  "#.....O}.....{\\.....#",
  "#......}}...{{......#",
  "#.......}}.{{.......#",
  "#........}.{........#",
  "#...................#",
  "#####################"
 }
},
{
 "Three Ways",
 "Red and blue each need two mirrors to come back inward.",
 {
  "#####################",
  "#...................#",
  "#....\\...../........#",
  "#...................#",
  "#..........R........#",
  "#...................#",
  "#.>..P..........G...#",
  "#...................#",
  "#..........B........#",
  "#...................#",
  "#..../.....\\........#",
  "#...................#",
  "#####################"
 }
},
{
 "Everything, Together",
 "Split it apart, then land all three colours on the same target.",
 {
  "#####################",
  "#...................#",
  "#....\\........./....#",
  "#...................#",
  "#...................#",
  "#...................#",
  "#.>..P.........O....#",
  "#...................#",
  "#...................#",
  "#...................#",
  "#..../.........\\....#",
  "#...................#",
  "#####################"
 }
},
{
 "The Last One",
 "Five mirrors are the wrong way round. Fix them and the shape closes.",
 {
  "#####################",
  "#....\\..}...{../....#",
  "#...{{..}}.{{..}}...#",
  "#......../.{........#",
  "#...................#",
  "#...}}.........{{...#",
  "#..../}.......{{....#",
  "#.....}}.....\\{.....#",
  "#......}}...{{......#",
  "#.......}}.{{.......#",
  "#........}}O........#",
  "#.........^.........#",
  "#####################"
 }
}
};

static const int GW = 21;
static const int GH = 13;

// =====================================================================
//  Light simulation
// =====================================================================

static const int DX[4] = {  0, 1, 0, -1 };   // 0 up, 1 right, 2 down, 3 left
static const int DY[4] = { -1, 0, 1,  0 };

struct Trace {
    int  cellH[GH][GW] = {};   // colour passing horizontally through a cell
    int  cellV[GH][GW] = {};   // colour passing vertically through a cell
    int  linkH[GH][GW] = {};   // colour on the gap between cell x and x+1
    int  glow [GH][GW] = {};   // colour landing on a mirror / prism / target
    bool solved = false;
};

struct Ray { int x, y, dir, col; };

static bool is_target(char c)    { return c=='O' || c=='R' || c=='G' || c=='B'; }
static bool is_mirror(char c)    { return c=='/' || c=='\\' || c=='{' || c=='}'; }
static bool is_flippable(char c) { return c=='/' || c=='\\'; }
static bool mirror_is_slash(char c) { return c=='/' || c=='{'; }
static bool is_emitter(char c)   { return c=='>' || c=='<' || c=='^' || c=='v'; }

static int target_need(char c) {
    switch (c) { case 'R': return 1; case 'G': return 2; case 'B': return 4; default: return 7; }
}
static int emitter_dir(char c) {
    switch (c) { case '^': return 0; case '>': return 1; case 'v': return 2; default: return 3; }
}

static Trace simulate(const std::vector<std::string>& g) {
    Trace t;
    int received[GH][GW] = {};
    int seen[GH][GW][4]  = {};

    std::deque<Ray> rays;
    for (int y = 0; y < GH; ++y)
        for (int x = 0; x < GW; ++x)
            if (is_emitter(g[y][x])) rays.push_back({ x, y, emitter_dir(g[y][x]), 7 });

    int guard = 0;
    while (!rays.empty() && guard++ < 40000) {
        Ray r = rays.front(); rays.pop_front();

        int nx = r.x + DX[r.dir], ny = r.y + DY[r.dir];
        if (nx < 0 || ny < 0 || nx >= GW || ny >= GH) continue;
        if (g[ny][nx] == '#') continue;
        if ((seen[ny][nx][r.dir] & r.col) == r.col) continue;   // already been here
        seen[ny][nx][r.dir] |= r.col;

        if (r.dir == 1) t.linkH[r.y][r.x] |= r.col;
        if (r.dir == 3) t.linkH[ny][nx]   |= r.col;

        char c = g[ny][nx];

        if (c == '.') {
            if (r.dir == 1 || r.dir == 3) t.cellH[ny][nx] |= r.col;
            else                          t.cellV[ny][nx] |= r.col;
            rays.push_back({ nx, ny, r.dir, r.col });
        }
        else if (is_mirror(c)) {
            //  '/' : up<->right, down<->left       '\' : up<->left, down<->right
            static const int SLASH[4] = { 1, 0, 3, 2 };
            static const int BACK [4] = { 3, 2, 1, 0 };
            t.glow[ny][nx] |= r.col;
            rays.push_back({ nx, ny, mirror_is_slash(c) ? SLASH[r.dir] : BACK[r.dir], r.col });
        }
        else if (c == 'P') {
            t.glow[ny][nx] |= r.col;
            if (r.col == 7) {
                rays.push_back({ nx, ny, (r.dir + 3) % 4, 1 });   // left  -> red
                rays.push_back({ nx, ny,  r.dir,          2 });   // ahead -> green
                rays.push_back({ nx, ny, (r.dir + 1) % 4, 4 });   // right -> blue
            } else {
                rays.push_back({ nx, ny, r.dir, r.col });
            }
        }
        else if (is_target(c)) {
            received[ny][nx] |= r.col;
            t.glow[ny][nx]   |= r.col;
        }
        // lamps absorb whatever hits them
    }

    bool any = false;
    for (int y = 0; y < GH; ++y)
        for (int x = 0; x < GW; ++x)
            if (is_target(g[y][x])) {
                if (received[y][x] != target_need(g[y][x])) return t;
                any = true;
            }
    t.solved = any;
    return t;
}

// =====================================================================
//  Drawing
// =====================================================================

static double g_time = 0.0;

// a slow wave travelling along the beams so the light looks alive
static bool pulse_bright(int x, int y) {
    return std::sin(g_time * 3.2 - (x + y) * 0.55) > -0.1;
}

static std::string render_grid(const std::vector<std::string>& g, const Trace& t,
                               int cx, int cy, bool show_cursor)
{
    std::string out;
    for (int y = 0; y < GH; ++y) {
        out += "  ";
        for (int x = 0; x < GW; ++x) {
            char c = g[y][x];
            bool bright = pulse_bright(x, y);
            std::string glyph, colour;

            if (c == '#') { glyph = "#"; colour = fg(236); }
            else if (c == '.') {
                int h = t.cellH[y][x], v = t.cellV[y][x];
                if (h && v)  { glyph = "+"; colour = fg(beam_colour(h | v, bright)); }
                else if (h)  { glyph = "-"; colour = fg(beam_colour(h, bright)); }
                else if (v)  { glyph = "|"; colour = fg(beam_colour(v, bright)); }
                else         { glyph = "."; colour = fg(234); }
            }
            else if (is_emitter(c)) { glyph = std::string(1, c); colour = BOLD + fg(223); }
            else if (is_mirror(c)) {
                glyph  = mirror_is_slash(c) ? "/" : "\\";
                int gl = t.glow[y][x];
                if (gl) colour = (is_flippable(c) ? BOLD : std::string())
                               + fg(beam_colour(gl, bright));
                else    colour = fg(is_flippable(c) ? 250 : 240);
            }
            else if (c == 'P') { glyph = "P"; colour = BOLD + fg(t.glow[y][x] ? 231 : 176); }
            else if (is_target(c)) {
                int need = target_need(c), got = t.glow[y][x];
                glyph  = std::string(1, c);
                colour = (got == need) ? BOLD + fg(beam_colour(need, bright))
                       : got           ? fg(131)
                                       : fg(243);
            }
            else { glyph = std::string(1, c); colour = RESET; }

            int lk = t.linkH[y][x];
            std::string link, lcol;
            if (x < GW - 1 && lk)                               { link = "-"; lcol = fg(beam_colour(lk, bright)); }
            else if (x < GW - 1 && c == '#' && g[y][x+1] == '#') { link = "#"; lcol = fg(236); }
            else                                                { link = " "; lcol = RESET; }

            if (show_cursor && x == cx && y == cy)
                out += INV + colour + glyph + RESET + lcol + link + RESET;
            else
                out += colour + glyph + RESET + lcol + link + RESET;
        }
        out += "\033[K\n";
    }
    return out;
}

static void draw_frame(const std::string& body) {
    std::cout << "\033[H" << body << "\033[J";
    std::cout.flush();
}

static void tick() {
    g_time += 0.05;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

// =====================================================================
//  Screens
// =====================================================================

static void title_screen() {
    static const std::vector<std::string> ART = {
        "  |    |   | |\\  /| |----- |\\   |",
        "  |    |   | | \\/ | |----  | \\  |",
        "  |    |   | |    | |----  |  \\ |",
        "  |___ |___| |    | |_____ |   \\|"
    };
    while (true) {
        Key k = key_poll();
        if (k == K_ENTER || k == K_SPACE) return;
        if (k == K_QUIT) { term_restore(); std::exit(0); }

        std::string s = "\033[K\n\033[K\n";
        for (size_t i = 0; i < ART.size(); ++i) {
            bool b = std::sin(g_time * 2.5 - (double)i * 0.7) > -0.2;
            s += "      " + BOLD + fg(b ? 231 : 250) + ART[i] + RESET + "\033[K\n";
        }
        s += "\033[K\n";
        s += "                " + fg(176) + "notes on light" + RESET + "\033[K\n";
        for (int i = 0; i < 4; ++i) s += "\033[K\n";
        bool blink = std::sin(g_time * 4.0) > 0;
        s += "      " + std::string(blink ? BOLD + fg(223) : fg(240))
           + "press ENTER" + RESET + "\033[K\n";
        draw_frame(s);
        tick();
    }
}

static void how_to_play() {
    struct Row { std::string sym; int col; std::string text; };
    static const std::vector<Row> ROWS = {
        { ">",  223, "a lamp. it sends out white light." },
        { "/",  250, "a mirror. stand on it, press SPACE, it flips." },
        { "\\", 240, "dim mirrors are fixed. those ones don't move." },
        { "P",  176, "a prism. it splits white into red, green, blue." },
        { "O",  231, "a target. it lights when the right colour lands." },
        { "#",  236, "a wall. light stops there." }
    };
    while (true) {
        Key k = key_poll();
        if (k == K_ENTER || k == K_SPACE) return;
        if (k == K_QUIT) { term_restore(); std::exit(0); }

        std::string s = "\033[K\n";
        s += "   " + BOLD + fg(231) + "how this works" + RESET + "\033[K\n\033[K\n";
        s += "   " + fg(245) + "Light leaves the lamp and travels in straight lines." + RESET + "\033[K\n";
        s += "   " + fg(245) + "Mirrors turn it. Your job is to steer it home." + RESET + "\033[K\n\033[K\n";
        for (const auto& r : ROWS)
            s += "     " + BOLD + fg(r.col) + r.sym + RESET
               + "   " + fg(248) + r.text + RESET + "\033[K\n";
        s += "\033[K\n";
        s += "   " + fg(245) + "arrow keys or WASD to move" + RESET + "\033[K\n";
        s += "   " + fg(245) + "SPACE flips the mirror you are standing on" + RESET + "\033[K\n";
        s += "   " + fg(245) + "H if you want a nudge      R starts the level over" + RESET + "\033[K\n\033[K\n";
        bool blink = std::sin(g_time * 4.0) > 0;
        s += "   " + std::string(blink ? BOLD + fg(223) : fg(240))
           + "press ENTER" + RESET + "\033[K\n";
        draw_frame(s);
        tick();
    }
}

// a fact, then a line, typed out one after the other
static void interlude(int index) {
    if (index >= (int)INTERLUDES.size()) return;
    const Interlude& in = INTERLUDES[index];
    double t0 = g_time;

    while (true) {
        Key k = key_poll();
        double el = g_time - t0;
        if ((k == K_ENTER || k == K_SPACE) && el > 0.5) return;
        if (k == K_QUIT) { term_restore(); std::exit(0); }

        double budget = el * 30.0;
        size_t n1 = (size_t)std::clamp(budget, 0.0, (double)in.fact.size());
        size_t n2 = (size_t)std::clamp(budget - (double)in.fact.size() - 14.0,
                                       0.0, (double)in.line.size());
        bool done = n2 >= in.line.size();

        std::string bar;
        for (int i = 0; i < 52; ++i)
            bar += fg(std::sin(g_time * 3.0 - i * 0.3) > -0.1 ? 231 : 244) + std::string("-");

        std::string s;
        for (int i = 0; i < 4; ++i) s += "\033[K\n";
        s += "     " + bar + RESET + "\033[K\n\033[K\n";
        s += "     " + fg(153) + in.fact.substr(0, n1) + RESET + "\033[K\n\033[K\n";
        s += "     " + BOLD + fg(223) + in.line.substr(0, n2) + RESET;
        if (n2 > 0 && !done && std::sin(g_time * 8.0) > 0) s += fg(223) + "_" + RESET;
        s += "\033[K\n\033[K\n";
        s += "     " + bar + RESET + "\033[K\n\033[K\n";
        s += "     " + std::string(done && std::sin(g_time * 4.0) > 0 ? fg(240) : fg(234))
           + "press ENTER" + RESET + "\033[K\n";

        draw_frame(s);
        tick();
    }
}

static void final_screen() {
    double t0 = g_time;
    while (true) {
        if (key_poll() == K_QUIT) return;
        double el = g_time - t0;

        const int WID = 46;
        std::string top, bot;
        for (int i = 0; i < WID; ++i) {
            top += fg(std::sin(g_time * 2.0 - i * 0.3) > -0.1 ? 231 : 250) + std::string("-");
            bot += fg(std::sin(g_time * 2.0 - (WID - i) * 0.3) > -0.1 ? 231 : 250) + std::string("-");
        }

        std::string s = "\033[K\n\033[K\n";
        s += "       " + top + RESET + "\033[K\n";

        double budget = el * 20.0;
        for (const auto& l : FINAL_MESSAGE) {
            size_t shown = (size_t)std::clamp(budget, 0.0, (double)l.size());
            budget -= (double)l.size() + 6.0;
            int pad = std::max(0, (WID - (int)l.size()) / 2);
            s += "       " + std::string(pad, ' ')
               + BOLD + fg(223) + l.substr(0, shown) + RESET + "\033[K\n";
        }

        s += "       " + bot + RESET + "\033[K\n\033[K\n";
        if (budget < -4.0)
            s += "       " + std::string(std::max(0, WID - (int)SIGN_OFF.size()), ' ')
               + fg(176) + SIGN_OFF + RESET + "\033[K\n";
        else s += "\033[K\n";
        s += "\033[K\n";
        s += "       " + std::string(el > 9.0 && std::sin(g_time * 4.0) > 0 ? fg(240) : fg(234))
           + "press Q to close" + RESET + "\033[K\n";

        draw_frame(s);
        tick();
    }
}

// =====================================================================
//  Playing a level
// =====================================================================

static void snap_to_flippable(const std::vector<std::string>& g, int& cx, int& cy) {
    for (int y = 0; y < GH; ++y)
        for (int x = 0; x < GW; ++x)
            if (is_flippable(g[y][x])) { cx = x; cy = y; return; }
}

static bool play_level(int index) {          // false = the player quit
    const Level& lv = LEVELS[index];
    std::vector<std::string> grid = lv.rows;
    int cx = 1, cy = 1;
    snap_to_flippable(grid, cx, cy);

    bool   show_hint = false;
    double solved_at = -1.0;
    double nudge_at  = -1.0;

    while (true) {
        switch (key_poll()) {
            case K_QUIT:  return false;
            case K_UP:    if (cy > 0)      --cy; break;
            case K_DOWN:  if (cy < GH - 1) ++cy; break;
            case K_LEFT:  if (cx > 0)      --cx; break;
            case K_RIGHT: if (cx < GW - 1) ++cx; break;
            case K_HINT:  show_hint = true; break;
            case K_RESET: grid = lv.rows; solved_at = -1.0; break;
            case K_SPACE: {
                char& c = grid[cy][cx];
                if      (c == '/')     c = '\\';
                else if (c == '\\')    c = '/';
                else if (is_mirror(c)) nudge_at = g_time;   // fixed one
                break;
            }
            default: break;
        }

        Trace t = simulate(grid);
        if (t.solved && solved_at < 0.0) solved_at = g_time;
        if (solved_at >= 0.0 && g_time - solved_at > 2.0) return true;

        std::string s;
        s += "  " + BOLD + fg(231) + lv.title + RESET
           + fg(240) + "     " + std::to_string(index + 1)
           + " / " + std::to_string((int)LEVELS.size()) + RESET + "\033[K\n\033[K\n";
        s += render_grid(grid, t, cx, cy, solved_at < 0.0);
        s += "\033[K\n";

        if (solved_at >= 0.0)
            s += "  " + BOLD + fg(227) + "the light gets through" + RESET + "\033[K\n";
        else if (nudge_at >= 0.0 && g_time - nudge_at < 1.8)
            s += "  " + fg(176) + "that one is fixed - try a brighter mirror" + RESET + "\033[K\n";
        else if (show_hint)
            s += "  " + fg(176) + lv.hint + RESET + "\033[K\n";
        else
            s += "  " + fg(240) + "arrows move   SPACE flip   H hint   R reset   Q quit"
               + RESET + "\033[K\n";

        draw_frame(s);
        tick();
    }
}

// =====================================================================
//  Self-test - brute-forces every flippable mirror combination
// =====================================================================

static int selftest() {
    bool all_ok = true;
    for (size_t li = 0; li < LEVELS.size(); ++li) {
        auto base = LEVELS[li].rows;

        if ((int)base.size() != GH) { std::cout << "level " << li+1 << ": wrong height\n"; return 1; }
        for (auto& r : base)
            if ((int)r.size() != GW) { std::cout << "level " << li+1 << ": wrong width\n"; return 1; }

        std::vector<std::pair<int,int>> mirrors;
        for (int y = 0; y < GH; ++y)
            for (int x = 0; x < GW; ++x)
                if (is_flippable(base[y][x])) mirrors.push_back({ x, y });

        int n = (int)mirrors.size();
        if (n > 22) { std::cout << "level " << li+1 << ": too many flippable mirrors\n"; return 1; }

        int solutions = 0, best = 99;
        for (long mask = 0; mask < (1L << n); ++mask) {
            auto g = base;
            int flips = 0;
            for (int i = 0; i < n; ++i) {
                char want = (mask >> i & 1) ? '\\' : '/';
                auto [x, y] = mirrors[i];
                if (g[y][x] != want) { g[y][x] = want; ++flips; }
            }
            if (simulate(g).solved) { ++solutions; best = std::min(best, flips); }
        }
        bool ok = (solutions == 1);
        all_ok &= ok;
        std::cout << "level " << li + 1 << "  " << LEVELS[li].title
                  << "\n    flippable=" << n
                  << "  solutions=" << solutions
                  << "  flips needed=" << (solutions ? std::to_string(best) : "-")
                  << "  " << (ok ? "OK" : (solutions == 0 ? "*** UNSOLVABLE ***"
                                                          : "*** NOT UNIQUE ***")) << "\n";
    }
    std::cout << (all_ok ? "\nall levels solvable, each with exactly one answer\n" : "\nFAILED\n");
    return all_ok ? 0 : 1;
}

// plain-text render, for checking layout without a terminal
static int preview(int n, bool solved) {
    if (n < 1 || n > (int)LEVELS.size()) return 1;
    auto g = LEVELS[n - 1].rows;

    if (solved) {
        std::vector<std::pair<int,int>> m;
        for (int y = 0; y < GH; ++y)
            for (int x = 0; x < GW; ++x)
                if (is_flippable(g[y][x])) m.push_back({ x, y });
        for (long mask = 0; mask < (1L << (int)m.size()); ++mask) {
            auto c = LEVELS[n - 1].rows;
            for (size_t i = 0; i < m.size(); ++i)
                c[m[i].second][m[i].first] = (mask >> i & 1) ? '\\' : '/';
            if (simulate(c).solved) { g = c; break; }
        }
    }

    Trace t = simulate(g);
    std::cout << LEVELS[n - 1].title << (t.solved ? "   [solved]" : "   [start]") << "\n";
    for (int y = 0; y < GH; ++y) {
        std::string line;
        for (int x = 0; x < GW; ++x) {
            char c = g[y][x];
            if (c == '.') {
                int h = t.cellH[y][x], v = t.cellV[y][x];
                line += (h && v) ? '+' : h ? '-' : v ? '|' : ' ';
            } else if (is_mirror(c)) line += mirror_is_slash(c) ? '/' : '\\';
            else line += c;
            line += (x < GW - 1 && t.linkH[y][x]) ? '-' : ' ';
        }
        std::cout << line << "\n";
    }
    return 0;
}

// =====================================================================

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--selftest") == 0) return selftest();
    if (argc > 2 && std::strcmp(argv[1], "--preview")  == 0)
        return preview(std::atoi(argv[2]), argc > 3);

    term_init();
    title_screen();
    how_to_play();

    for (size_t i = 0; i < LEVELS.size(); ++i) {
        if (!play_level((int)i)) { term_restore(); return 0; }
        if (i + 1 < LEVELS.size()) interlude((int)i);
    }
    final_screen();
    term_restore();

    // leave the message behind in her real terminal
    std::cout << "\n";
    for (const auto& l : FINAL_MESSAGE)
        std::cout << "       " << BOLD << fg(223) << l << RESET << "\n";
    std::cout << "       " << fg(176) << SIGN_OFF << RESET << "\n\n";
    return 0;
}
