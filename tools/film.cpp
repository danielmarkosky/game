// Films the game, headless: starts in a room with every ability, plays a little script of inputs and
// lays the frames out on a contact sheet, to look at how something moves without playing it.
//
//   ./film <room> <sheet.png> [script...] [--every N] [--frames dir] [--crop x,y,w,h] [--scale S] [--no-glow]
//
// The script is a list of steps, each lasting until the next:
//   r0.5 / l0.5     run right / left for half a second (held: the step's own time)
//   w0.5            nothing held for half a second
//   j               press jump (held until the next w, r or l without a +j)
//   r0.4+j          run right with jump held
//   u0.4 / d0.4     hold up / down (reel in, let out) for that long, keeping the rope
//   t<dx>,<dy>      throw the rope at that point from the player (world pixels, y up) and keep holding
//   x               let go of the rope
// Every Nth frame (at 60 a second; 4 by default) goes on the sheet, four to a row: the whole screen
// twice as big, or with --crop just that part of it (in the screen's 320 x 180), --scale times.
#include "src/Config.h"
#include "src/Game.h"
#include "src/Physics.h"
#include "src/Save.h"
#include "src/World.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::cerr << "usage: film <room> <sheet.png> [steps...] [--every N] [--frames dir]" << std::endl;
        return 1;
    }
    loadPhysics(config::assetPath("physics.txt"));
    const std::vector<LevelInfo> levels = loadWorld(config::assetPath("world.ldtk"));
    const std::string roomName = argv[1], sheetPath = argv[2];
    auto room = std::find_if(levels.begin(), levels.end(), [&](const LevelInfo& l) { return l.name == roomName; });
    if (room == levels.end()) {
        std::cerr << "no room called " << roomName << std::endl;
        return 1;
    }
    std::vector<std::string> steps;
    int every = 4;
    std::string framesDir;
    sf::IntRect crop(0, 0, config::GAME_WIDTH, config::GAME_HEIGHT);
    unsigned scale = 2;
    bool glow = true;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--every" && i + 1 < argc) every = std::max(1, std::stoi(argv[++i]));
        else if (a == "--no-glow") glow = false;
        else if (a == "--frames" && i + 1 < argc) framesDir = argv[++i];
        else if (a == "--scale" && i + 1 < argc) scale = static_cast<unsigned>(std::max(1, std::stoi(argv[++i])));
        else if (a == "--crop" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%d,%d,%d,%d", &crop.left, &crop.top, &crop.width, &crop.height) != 4) {
                std::cerr << "--crop x,y,w,h" << std::endl;
                return 1;
            }
        }
        else steps.push_back(a);
    }
    const auto saves = std::filesystem::temp_directory_path() / "tether_film";
    std::filesystem::remove_all(saves);
    std::filesystem::create_directories(saves);
    if (!glow) {
        Settings settings;
        settings.glow = false;
        SaveFiles(saves.string()).saveSettings(settings);
    }
    Game game(levels, {.testing = true, .startRoom = static_cast<size_t>(room - levels.begin()), .headless = true, .saveFolder = saves.string()});
    game.advance(0.6f); // the room's name fading in, landing

    std::vector<sf::Image> frames;
    int frameCount = 0;
    const auto tick = [&](PlayerInput in) {
        game.advance(1.f / 60.f, in);
        if (frameCount++ % every == 0) frames.push_back(game.screenshot());
    };

    bool roping = false, jumpHeld = false;
    sf::Vector2f ropeAt;
    for (const std::string& step : steps) {
        PlayerInput in;
        in.ropeHeld = roping;
        in.aim = ropeAt;
        const char kind = step[0];
        const bool plusJump = step.find("+j") != std::string::npos;
        float seconds = 0.f;
        if (kind == 'j') {
            jumpHeld = true;
            in.jumpPressed = in.jumpHeld = true;
            tick(in);
            continue;
        }
        if (kind == 'x') {
            roping = false;
            in.ropeHeld = false;
            tick(in);
            continue;
        }
        if (kind == 't') {
            const auto comma = step.find(',');
            const sf::Vector2f offset(std::stof(step.substr(1, comma - 1)), std::stof(step.substr(comma + 1)));
            ropeAt = game.playerPosition() + offset;
            roping = true;
            in.aim = ropeAt;
            in.ropePressed = in.ropeHeld = true;
            in.jumpHeld = jumpHeld;
            tick(in);
            continue;
        }
        seconds = std::stof(step.substr(1, step.find('+') == std::string::npos ? std::string::npos : step.find('+') - 1));
        if (kind == 'r') in.moveX = 1.f;
        if (kind == 'l') in.moveX = -1.f;
        if (kind == 'u') in.moveY = 1.f;
        if (kind == 'd') in.moveY = -1.f;
        jumpHeld = jumpHeld && plusJump;
        in.jumpHeld = jumpHeld;
        for (float t = 0.f; t < seconds; t += 1.f / 60.f) tick(in);
    }
    if (frames.empty()) frames.push_back(game.screenshot());

    if (!framesDir.empty()) {
        std::filesystem::create_directories(framesDir);
        for (size_t i = 0; i < frames.size(); ++i) {
            char name[32];
            std::snprintf(name, sizeof name, "/%03zu.png", i);
            frames[i].saveToFile(framesDir + name);
        }
    }
    // The sheet: each frame (or the part cropped) bigger, with a gap.
    constexpr unsigned GAP = 4, PER_ROW = 4;
    const unsigned w = static_cast<unsigned>(crop.width) * scale, h = static_cast<unsigned>(crop.height) * scale;
    const unsigned cols = std::min<unsigned>(PER_ROW, static_cast<unsigned>(frames.size()));
    const unsigned rows = static_cast<unsigned>((frames.size() + PER_ROW - 1) / PER_ROW);
    sf::Image sheet;
    sheet.create(cols * (w + GAP), rows * (h + GAP), sf::Color(255, 0, 255));
    for (size_t i = 0; i < frames.size(); ++i) {
        const unsigned ox = static_cast<unsigned>(i % PER_ROW) * (w + GAP), oy = static_cast<unsigned>(i / PER_ROW) * (h + GAP);
        for (unsigned y = 0; y < h; ++y) {
            for (unsigned x = 0; x < w; ++x) sheet.setPixel(ox + x, oy + y, frames[i].getPixel(crop.left + x / scale, crop.top + y / scale));
        }
    }
    sheet.saveToFile(sheetPath);
    std::cout << frames.size() << " frames, " << game.roomName() << std::endl;
    return 0;
}
