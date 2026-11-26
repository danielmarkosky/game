// Game: drawing it all.
#include "Game.h"
#include "src/GameShared.h"
#include "src/Hud.h"
#include "src/Outfits.h"
#include "src/Regions.h"
#include "src/Props.h"
#include "src/Text.h"
#include "src/utils.h"
#include <algorithm>
#include <cmath>

using namespace game_detail;

// ---------------------------------------------------------------------------------------------
// Drawing

void Game::renderCanvas()
{
    player->setSitting(sitting.has_value() || waking);
    canvas.clear();
    if (!inGame()) {
        drawWorld(titleCamera(), false);
    } else {
        sf::Vector2f cam = drawCamera();
        if (shake > 0.f && settings.screenShake && screen == Screen::Playing) {
            std::uniform_real_distribution<float> offset(-1.f, 1.f);
            float amount = SHAKE_PIXELS * shake / SHAKE_TIME;
            cam += sf::Vector2f(std::round(offset(rng) * amount), std::round(offset(rng) * amount));
        }
        drawWorld(cam);
    }
    if (settings.glow) {
        canvas.display();
        postFx.apply(canvas);
    }

    if (screen == Screen::Playing) {
        if (deathTimer <= 0.f) drawAim();
        drawHud();
    } else {
        if (screen == Screen::Paused) drawHud();
        drawMenuScreen();
        if (!input.usingPad()) drawCrosshair(input.mousePosition(), hud::GREY);
    }
    if (fade > 0.f) hud::dim(canvas, static_cast<sf::Uint8>(255.f * fade / FADE_TIME));
    canvas.display();
}

void Game::render()
{
    renderCanvas();
    window->clear();
    const sf::FloatRect area = canvasRect(window->getSize());
    sf::Sprite scaledSprite(canvas.getTexture());
    scaledSprite.setPosition(area.left, area.top);
    scaledSprite.setScale(area.width / config::GAME_WIDTH, area.height / config::GAME_HEIGHT);
    window->draw(scaledSprite);
    window->display();
}

void Game::drawWorld(sf::Vector2f cam, bool withPlayer)
{
    drawRooms(cam);
    if (withPlayer) {
        if (hasDog()) dog.draw(canvas, *player, cam, clockTime);
        if (deathTimer <= 0.f || frozenDying()) {
            player->setFlash(frozenDying() ? 1.f : respawnGlow / RESPAWN_GLOW);
            player->draw(canvas, cam);
            // In a cart: its sides in front of your legs.
            if (player->isRiding()) level->drawRiddenCart(canvas, cam, player->getPosition() + sf::Vector2f(Player::WIDTH * 0.5f, 0.f), clockTime);
        }
    }
    drawFront();
    if (screen != Screen::Complete) particles.draw(canvas, cam); // the confetti goes over the dimmed screen
    drawAir(cam);
}

void Game::drawAir(sf::Vector2f cam)
{
    ambience.drawNear(canvas);
    // In dark places the player carries a little light; more, with a lamp on your hat.
    const bool lamp = progress.outfit == outfits::MINER;
    if (deathTimer <= 0.f && ambience.isDark()) {
        lights.push_back({viewCoordinates(player->centre(), cam), lamp ? 64.f : 34.f, lamp ? sf::Color(220, 200, 150, 255) : sf::Color(150, 140, 170, 255)});
    } else if (deathTimer <= 0.f && ambience.darkness() > 0.f) {
        lights.push_back({viewCoordinates(player->centre(), cam), 46.f, sf::Color(90, 85, 110, static_cast<sf::Uint8>(160.f * ambience.darkness()))});
    }
    ambience.drawLight(canvas, lights);
    drawBeams();
}

void Game::drawBeams()
{
    // Soft light falling through a crack: widening as it goes down, fading out, swaying a little,
    // with dust drifting in it. Added on, so it brightens what it falls on.
    const sf::RenderStates add(sf::BlendAdd);
    for (const Beam& beam : beams) {
        const float sway = std::sin(clockTime * 0.4f + beam.seed) * 3.f;
        const sf::Vector2f top = beam.top, bottom = beam.top + sf::Vector2f(sway, beam.length);
        const float topHalf = 5.f, bottomHalf = 14.f;
        const sf::Color bright(255, 238, 200, 42), none(255, 238, 200, 0);
        const sf::Vertex quad[] = {{top + sf::Vector2f(-topHalf, 0.f), bright}, {top + sf::Vector2f(topHalf, 0.f), bright},
                                   {bottom + sf::Vector2f(bottomHalf, 0.f), none}, {bottom + sf::Vector2f(-bottomHalf, 0.f), none}};
        canvas.draw(quad, 4, sf::Quads, add);
        // A narrower, brighter core.
        const sf::Vertex core[] = {{top + sf::Vector2f(-2.f, 0.f), bright}, {top + sf::Vector2f(2.f, 0.f), bright},
                                   {bottom + sf::Vector2f(6.f, 0.f), none}, {bottom + sf::Vector2f(-6.f, 0.f), none}};
        canvas.draw(core, 4, sf::Quads, add);
        for (int i = 0; i < 12; ++i) {
            const float along = std::fmod(clockTime * (4.f + i % 3) + i * 23.7f + beam.seed, beam.length);
            const float t = along / beam.length;
            const float half = topHalf + (bottomHalf - topHalf) * t;
            const float x = top.x + sway * t + std::sin(clockTime * 0.6f + i * 1.7f) * half * 0.8f;
            const auto alpha = static_cast<sf::Uint8>(90.f * (1.f - t) * (0.5f + 0.5f * std::sin(clockTime * 1.3f + i)));
            hud::fillRect(canvas, {std::floor(x), std::floor(top.y + along), 1.f, 1.f}, sf::Color(255, 240, 210, alpha));
        }
    }
}

void Game::drawFront()
{
    // Hidden passages, over you: in one, they fade away round you.
    for (const auto& [room, roomCam] : roomsDrawn) {
        rooms[room]->drawHidden(canvas, roomCam, player->centre() + roomOrigin(levelIndex) - roomOrigin(room));
    }
    for (const auto& [room, roomCam] : roomsDrawn) rooms[room]->drawWater(canvas, roomCam, clockTime);
    // Waterfalls: streaks of water running down, paler in the middle, and foam where they land.
    sf::VertexArray quads(sf::Quads);
    auto dot = [&](float x, float y, float w, float h, sf::Color c) {
        quads.append({{x, y}, c});
        quads.append({{x + w, y}, c});
        quads.append({{x + w, y + h}, c});
        quads.append({{x, y + h}, c});
    };
    constexpr int HALF = 7;
    for (const Fall& fall : falls) {
        const float left = std::floor(fall.top.x), top = std::floor(fall.top.y);
        for (int c = -HALF; c < HALF; ++c) {
            const float speed = 110.f + 18.f * static_cast<float>((c * 7 + 11) % 4);
            const bool edge = c == -HALF || c == HALF - 1;
            for (int y = 0; y < static_cast<int>(fall.length); ++y) {
                const float t = static_cast<float>(y) - clockTime * speed;
                const float streak = std::sin(t * 0.19f + c * 1.7f + fall.seed) + 0.8f * std::sin(t * 0.061f + c * 0.9f);
                sf::Color colour = streak > 1.2f ? sf::Color(225, 250, 255, 200) : streak > 0.1f ? sf::Color(130, 215, 240, 160) : sf::Color(60, 150, 205, 140);
                if (edge) colour.a = static_cast<sf::Uint8>(colour.a / 2);
                dot(left + static_cast<float>(c), top + static_cast<float>(y), 1.f, 1.f, colour);
            }
        }
        // Foam, churning where it meets the water.
        const float bottom = top + fall.length;
        for (int i = 0; i < 18; ++i) {
            const float x = left + std::sin(clockTime * (3.f + i % 4) + i * 2.3f) * (HALF + 3.f);
            const float y = bottom - 1.f - std::abs(std::sin(clockTime * 4.f + i * 1.1f)) * 4.f;
            const float size = i % 3 == 0 ? 2.f : 1.f;
            dot(std::floor(x), std::floor(y), size, size, sf::Color(235, 250, 255, 160));
        }
    }
    canvas.draw(quads);
}

void Game::drawRooms(sf::Vector2f cam)
{
    // Rooms narrower or lower than the screen show what's around them, and that's the rooms next
    // door, so a gap in the wall leads somewhere. Everything is drawn in the current room's
    // coordinates; another room is just offset by where it is on the map.
    const sf::Vector2f origin = roomOrigin(levelIndex);
    const sf::FloatRect screen(0.f, 0.f, config::GAME_WIDTH, config::GAME_HEIGHT);
    const float scroll = cam.x + origin.x;
    struct Visible
    {
        size_t index;
        sf::Vector2f cam; // in that room's coordinates
        sf::FloatRect area; // of the screen
    };
    std::vector<Visible> visible;
    for (size_t ii = 0; ii < rooms.size(); ++ii) {
        const sf::Vector2f roomCam = cam + origin - roomOrigin(ii);
        const sf::FloatRect b = rooms[ii]->bounds();
        sf::FloatRect area;
        if (screen.intersects({viewCoordinates({b.left, b.top + b.height}, roomCam), {b.width, b.height}}, area)) {
            visible.push_back({ii, roomCam, area});
        }
    }

    // Each room has its own scenery behind it, so going into another theme the new scenery comes
    // into view with the room while the parallax carries on across the seam.
    drawBackground(canvas, level->theme(), scroll);
    // Near a doorway into somewhere that looks different, its scenery coming in over this one's.
    if (const auto next = inGame() ? nextDoorLook() : std::nullopt) {
        backdrop.clear(sf::Color::Transparent);
        drawBackground(backdrop, rooms[next->room]->theme(), scroll);
        backdrop.display();
        sf::Sprite beyond(backdrop.getTexture());
        beyond.setColor(sf::Color(255, 255, 255, static_cast<sf::Uint8>(255.f * next->amount)));
        canvas.draw(beyond);
    }
    for (const Visible& v : visible) {
        if (&rooms[v.index]->theme() != &level->theme()) drawBackdrop(rooms[v.index]->theme(), scroll, v.area);
    }
    ambience.drawFar(canvas);
    lights.clear();
    beams.clear();
    falls.clear();
    roomsDrawn.clear();
    auto owned = [this](const std::string& ability) { return hasAbility(ability); };
    auto holds = [this](const std::string& fact) { return hasFact(fact); };
    for (const Visible& v : visible) {
        std::optional<sf::Vector2f> flag;
        if (v.index == levelIndex) flag = checkpoint;
        else if (transition && v.index == transition->from) flag = transition->fromCheckpoint;
        roomsDrawn.emplace_back(v.index, v.cam);
        rooms[v.index]->draw(canvas, v.cam);
        rooms[v.index]->drawProps(canvas, v.cam, clockTime, holds);
        rooms[v.index]->drawMoving(canvas, v.cam, clockTime);
        // The cart you're in isn't still standing there; one left at the end of the line is.
        if (!(v.index == levelIndex && player->isRiding())) {
            rooms[v.index]->drawCarts(canvas, v.cam, [this](const Cart& cart) { return cartReady(cart); });
        }
        if (parked && parked->first == v.index && !player->isRiding()) rooms[v.index]->drawRiddenCart(canvas, v.cam, parked->second, 0.f);
        if (hasAbility("stopwatch")) rooms[v.index]->drawTrials(canvas, v.cam, clockTime);
        rooms[v.index]->drawMarkers(canvas, v.cam, flag, clockTime);
        std::optional<size_t> saved;
        for (size_t bench = 0; bench < rooms[v.index]->benches().size(); ++bench) {
            if (benchKey(v.index, bench) == progress.bench) saved = bench;
        }
        rooms[v.index]->drawBenches(canvas, v.cam, saved, clockTime);
        rooms[v.index]->drawLevers(canvas, v.cam);
        rooms[v.index]->drawPickups(canvas, v.cam, clockTime, owned);
        rooms[v.index]->drawGems(canvas, v.cam, clockTime, [&](size_t gem) { return gemFound(v.index, gem); });
        // What shines: lamps and fires, gems still to find, things to pick up, benches.
        const Level& room = *rooms[v.index];
        for (const Prop& prop : room.props()) {
            if (prop.kind == props::LIGHT_SHAFT || prop.kind == props::WATERFALL) {
                // Down from its tile to the first rock under it (or water, for a waterfall).
                const bool water = prop.kind == props::WATERFALL;
                const int x = static_cast<int>(prop.position.x / Level::TILE_SIZE), y = static_cast<int>(prop.position.y / Level::TILE_SIZE);
                const float length = static_cast<float>(y + 1 - fallFloor(room, x, y, water)) * Level::TILE_SIZE;
                if (water) {
                    // Two tiles wide: its tile and the one to the right. A glow where it lands.
                    const sf::Vector2f top = viewCoordinates(prop.position + sf::Vector2f(Level::TILE_SIZE, Level::TILE_SIZE), v.cam);
                    falls.push_back({top, length, prop.position.x});
                    lights.push_back({top + sf::Vector2f(0.f, length), 32.f, sf::Color(90, 210, 240, 80)});
                    continue;
                }
                const sf::Vector2f top = viewCoordinates(prop.position + sf::Vector2f(Level::TILE_SIZE * 0.5f, Level::TILE_SIZE), v.cam);
                beams.push_back({top, length, prop.position.x});
                continue;
            }
            if (!prop.needs.empty() && !hasFact(prop.needs)) continue; // not lit yet
            const PropInfo* info = props::find(prop.kind);
            if (!info || info->lightRadius <= 0.f) continue;
            if (room.isDark() && prop.kind == "lantern_post") continue; // a dark room's lamps are lit with the rope
            const float h = static_cast<float>(info->rect.height);
            const sf::Vector2f middle = prop.position + sf::Vector2f(Level::TILE_SIZE * 0.5f, info->hangs ? Level::TILE_SIZE - h * 0.6f : h * 0.5f);
            const float flicker = info->fps > 0.f ? 1.f + 0.07f * std::sin(clockTime * 11.f + prop.position.x) : 1.f;
            sf::Color colour = info->light;
            colour.a = 105;
            lights.push_back({viewCoordinates(middle, v.cam), info->lightRadius * 0.85f * flicker, colour});
        }
        for (size_t gem = 0; gem < room.gems().size(); ++gem) {
            if (!gemFound(v.index, gem)) lights.push_back({viewCoordinates(room.gems()[gem] + sf::Vector2f(4.f, 4.f), v.cam), 13.f, sf::Color(60, 150, 170, 100)});
        }
        {
            // The water glows faintly along its surface, swelling and fading.
            const sf::FloatRect b = room.bounds();
            const int x0 = static_cast<int>(b.left / Level::TILE_SIZE), y0 = static_cast<int>(b.top / Level::TILE_SIZE);
            const int x1 = x0 + static_cast<int>(b.width / Level::TILE_SIZE), y1 = y0 + static_cast<int>(b.height / Level::TILE_SIZE);
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; x += 3) {
                    if (!room.isWater(x, y) || room.isWater(x, y + 1)) continue;
                    const sf::Vector2f at(x * Level::TILE_SIZE + 4.f, y * Level::TILE_SIZE + 4.f);
                    const float swell = 0.5f + 0.5f * std::sin(clockTime * 0.9f + x * 0.7f);
                    lights.push_back({viewCoordinates(at, v.cam), 18.f + 4.f * swell, sf::Color(70, 200, 230, static_cast<sf::Uint8>(45 + 30 * swell))});
                }
            }
        }
        for (const Lamp& lamp : room.lamps()) {
            const sf::Vector2f middle = lamp.position + sf::Vector2f(Level::TILE_SIZE * 0.5f, Level::TILE_SIZE * 0.4f);
            if (lamp.lit) lights.push_back({viewCoordinates(middle, v.cam), 56.f * (1.f + 0.04f * std::sin(clockTime * 9.f + middle.x)), sf::Color(255, 200, 120, 140)});
            else lights.push_back({viewCoordinates(middle, v.cam), 7.f, sf::Color(120, 120, 150, 120)}); // a glint, to find it by
        }
        for (const Fire& fire : room.fires()) {
            if (!room.isBurning(fire)) continue;
            const float flicker = 1.f + 0.08f * std::sin(clockTime * 13.f + fire.position.x);
            const float height = fire.flue ? fire.top - fire.position.y : 8.f;
            for (float up = 6.f; up <= height; up += 24.f) {
                lights.push_back({viewCoordinates(fire.position + sf::Vector2f(4.f, up), v.cam), 44.f * flicker, sf::Color(255, 150, 70, 130)});
            }
        }
        for (const Plate& plate : room.plates()) {
            if (plate.down) lights.push_back({viewCoordinates(plate.position + sf::Vector2f(8.f, 1.f), v.cam), 20.f, sf::Color(90, 230, 200, 110)});
        }
        for (const Pickup& pickup : room.pickups()) {
            if (!hasAbility(pickup.ability)) lights.push_back({viewCoordinates(pickup.position + sf::Vector2f(4.f, 6.f), v.cam), 24.f, sf::Color(170, 140, 60, 120)});
        }
        for (const sf::Vector2f& bench : room.benches()) {
            lights.push_back({viewCoordinates(bench + sf::Vector2f(Level::BENCH_WIDTH * 0.5f, 6.f), v.cam), 26.f, sf::Color(150, 110, 60, 90)});
        }
        for (const Npc& npc : rooms[v.index]->npcs()) {
            if (!isAround(npc)) continue;
            const sf::Vector2f feet = npc.position + sf::Vector2f(Level::TILE_SIZE * 0.5f, 0.f);
            // Turned towards the player, and not all breathing in step.
            const bool facingLeft = v.index == levelIndex && player->centre().x < feet.x;
            player->drawFigure(canvas, Player::lookNamed(npc.look), viewCoordinates(feet, v.cam), facingLeft, clockTime + feet.x * 0.37f, 1.f,
                               npc.sitting);
        }
    }
}

void Game::drawBackdrop(const Theme& theme, float scrollX, sf::FloatRect area)
{
    backdrop.clear(sf::Color::Transparent);
    drawBackground(backdrop, theme, scrollX);
    backdrop.display();
    // The area, grown past each edge that's a seam (not the edge of the screen) by half the width
    // of the fade, which goes from nothing there to all of it as far inside.
    constexpr float FADE = 28.f;
    const float W = config::GAME_WIDTH, H = config::GAME_HEIGHT;
    const auto edges = [&](float from, float to, float size, float* at, float* alpha) {
        const bool before = from > 0.5f, after = to < size - 0.5f;
        if (before) from = std::max(0.f, from - FADE * 0.5f);
        if (after) to = std::min(size, to + FADE * 0.5f);
        const float middle = (from + to) * 0.5f;
        at[0] = from;
        at[1] = before ? std::min(from + FADE, middle) : from;
        at[2] = after ? std::max(to - FADE, middle) : to;
        at[3] = to;
        alpha[0] = before ? 0.f : 1.f;
        alpha[1] = alpha[2] = 1.f;
        alpha[3] = after ? 0.f : 1.f;
    };
    float xs[4], ax[4], ys[4], ay[4];
    edges(area.left, area.left + area.width, W, xs, ax);
    edges(area.top, area.top + area.height, H, ys, ay);
    sf::VertexArray quads(sf::Quads);
    const auto corner = [&](int i, int j) {
        const sf::Vector2f at(xs[i], ys[j]);
        quads.append(sf::Vertex(at, sf::Color(255, 255, 255, static_cast<sf::Uint8>(255.f * ax[i] * ay[j])), at));
    };
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            corner(i, j);
            corner(i + 1, j);
            corner(i + 1, j + 1);
            corner(i, j + 1);
        }
    }
    canvas.draw(quads, &backdrop.getTexture());
}

void Game::drawBackground(sf::RenderTarget& target, const Theme& theme, float scrollX)
{
    // The sky, then two layers of scenery, each scrolling slower than the level the further back
    // it is, for depth.
    const float parallax[] = {0.05f, 0.15f, 0.35f};
    for (size_t i = 0; i < theme.layers.size(); ++i) {
        sf::Sprite sprite(theme.layers[i]);
        int offset = static_cast<int>(std::round(scrollX * parallax[i]));
        sprite.setTextureRect(sf::IntRect(offset, 0, config::GAME_WIDTH, config::GAME_HEIGHT));
        target.draw(sprite);
    }
}

void Game::drawAim()
{
    const bool pad = input.usingPad() && !playedMouse;
    const sf::Vector2f mouse = playedMouse.value_or(input.mousePosition());
    if (!pad && pauseButton().contains(mouse)) {
        drawCrosshair(mouse, hud::GREY);
        return;
    }
    const sf::Vector2f aim = aimPoint();

    // Show where the rope would stick, so you know before you shoot. With the stick the crosshair
    // goes there too, or as far as the rope reaches.
    std::optional<sf::Vector2f> hook;
    if (!player->getRope() && player->canShootRope()) {
        if ((hook = player->ropeTarget(aim))) {
            sf::Vector2f p = viewCoordinates(*hook, drawCamera());
            hud::fillRect(canvas, {std::floor(p.x) - 1.f, std::floor(p.y) - 1.f, 2.f, 2.f}, sf::Color(255, 255, 255, 200));
        } else if (auto hit = player->aimHit(aim); hit && (hit->kind == RopeHit::Kind::Lever || hit->kind == RopeHit::Kind::Lamp)) {
            // Something it tugs: a lever, a lamp.
            sf::Vector2f p = viewCoordinates(hit->point, drawCamera());
            hud::fillRect(canvas, {std::floor(p.x) - 1.f, std::floor(p.y) - 1.f, 2.f, 2.f}, hud::GOLD);
        } else if (auto fire = player->aimHit(aim); fire && fire->kind == RopeHit::Kind::Fire) {
            // In the way: it'd burn through there.
            sf::Vector2f p = viewCoordinates(fire->point, drawCamera());
            hud::fillRect(canvas, {std::floor(p.x) - 1.f, std::floor(p.y) - 1.f, 2.f, 2.f}, sf::Color(255, 150, 60, 200));
        } else if (auto bounce = player->ropeBounce(aim)) {
            // Rock in range, but no pick yet: a dim red dot where the rope would bounce off.
            sf::Vector2f p = viewCoordinates(*bounce, drawCamera());
            hud::fillRect(canvas, {std::floor(p.x) - 1.f, std::floor(p.y) - 1.f, 2.f, 2.f}, sf::Color(230, 90, 90, 150));
        }
    }
    if (pad && player->getRope()) return; // swinging: the stick reels, it doesn't aim
    const sf::Vector2f at = pad ? viewCoordinates(hook ? *hook : aim, drawCamera()) : mouse;
    drawCrosshair(at, hook ? sf::Color(255, 255, 255) : sf::Color(150, 150, 170, 180));
}

void Game::drawCrosshair(sf::Vector2f at, sf::Color color)
{
    const float mx = std::floor(at.x), my = std::floor(at.y);
    // With a dark shadow, so it shows up on the bright daylight sky too.
    for (auto [offset, c] : {std::pair{1.f, sf::Color(0, 0, 0, 140)}, std::pair{0.f, color}}) {
        hud::fillRect(canvas, {mx - 3.f + offset, my + offset, 2.f, 1.f}, c);
        hud::fillRect(canvas, {mx + 2.f + offset, my + offset, 2.f, 1.f}, c);
        hud::fillRect(canvas, {mx + offset, my - 3.f + offset, 1.f, 2.f}, c);
        hud::fillRect(canvas, {mx + offset, my + 2.f + offset, 1.f, 2.f}, c);
    }
}

void Game::drawHud()
{
    if (deathFlash > 0.f) {
        auto alpha = static_cast<sf::Uint8>(80.f * deathFlash / DEATH_TIME);
        hud::fillRect(canvas, {0.f, 0.f, float(config::GAME_WIDTH), float(config::GAME_HEIGHT)}, sf::Color(200, 30, 40, alpha));
    }

    if (settings.showTimer) {
        hud::drawText(canvas, hud::formatTime(progress.playTime), {4.f, 4.f}, hud::WHITE);
        hud::drawText(canvas, "x" + std::to_string(progress.deaths), {4.f, 11.f}, hud::RED);
    }
    // Bars over your head that go red at the end: holding on to a wall, how much strength is left;
    // under water, how much air.
    const auto meter = [this](float above, float left, sf::Color color) {
        const sf::Vector2f p = viewCoordinates(player->centre() + sf::Vector2f(0.f, above), drawCamera());
        const sf::FloatRect bar(std::floor(p.x) - 5.f, std::floor(p.y), 10.f, 2.f);
        hud::fillRect(canvas, {bar.left - 1.f, bar.top - 1.f, bar.width + 2.f, bar.height + 2.f}, sf::Color(14, 14, 22, 200));
        const bool flash = left < 0.25f && std::fmod(clockTime, 0.3f) < 0.15f;
        hud::fillRect(canvas, {bar.left, bar.top, std::round(bar.width * left), bar.height}, left < 0.25f ? (flash ? hud::WHITE : hud::RED) : color);
    };
    bool climbBar = false;
    if (screen == Screen::Playing && (player->isClinging() || (player->staminaLeft() < 1.f && !player->isGrounded()))) {
        meter(10.f, player->staminaLeft(), hud::GOLD);
        climbBar = true;
    }
    if (screen == Screen::Playing && player->airLeft() < 1.f && deathTimer <= 0.f) meter(climbBar ? 14.f : 10.f, player->airLeft(), hud::CYAN);

    // Someone to talk to, or a bench to sit on: a little bubble above saying which key.
    std::optional<sf::Vector2f> bubbleAt;
    if (screen == Screen::Playing) {
        if (const Npc* npc = npcInReach()) bubbleAt = npc->position + sf::Vector2f(Level::TILE_SIZE * 0.5f, 24.f);
        else if (auto bench = sitting ? std::nullopt : benchInReach()) bubbleAt = level->benches()[*bench] + sf::Vector2f(Level::BENCH_WIDTH * 0.5f, 20.f);
        else if (auto lever = leverInReach()) bubbleAt = level->levers()[*lever] + sf::Vector2f(4.f, 20.f);
    }
    if (bubbleAt) {
        const float bob = std::round(std::sin(clockTime * 4.f));
        const sf::Vector2f p = viewCoordinates(*bubbleAt + sf::Vector2f(0.f, bob), drawCamera());
        // Up works too, but on the gamepad the button is easier.
        const std::string key = input.usingPad() ? hint(controls::Action::Interact) : hint(controls::Action::Up);
        const float width = hud::textWidth(key) + 8.f;
        const sf::FloatRect bubble(std::floor(p.x - width * 0.5f), std::floor(p.y), width, 9.f);
        hud::fillRect(canvas, {bubble.left, bubble.top, bubble.width, bubble.height}, sf::Color(14, 14, 22, 220));
        hud::frame(canvas, bubble, hud::withAlpha(hud::WHITE, 160));
        hud::drawText(canvas, key, {bubble.left + 4.f, bubble.top + 2.f}, hud::WHITE);
    }
    if (waking && screen == Screen::Playing && titleTimer <= 0.f) {
        const std::string move = input.usingPad() ? "STICK" : hint(controls::Action::Left) + " / " + hint(controls::Action::Right);
        hud::drawCentred(canvas, move + (player->isSwimming() ? " - SWIM" : " - GET UP"), HALF_W, 168.f, hud::withAlpha(hud::GREY, 200));
    }
    // The knot: what the key does now.
    if (screen == Screen::Playing && !sitting && (player->canTie() || (player->isTied() && player->isGrounded()))) {
        hud::drawCentred(canvas, hint(controls::Action::Interact) + (player->isTied() ? " - UNTIE" : " - TIE IT OFF"), HALF_W, 168.f,
                         hud::withAlpha(hud::GREY, 200));
    }
    if (sitting && screen == Screen::Playing) {
        const std::string getUp = "MOVE - GET UP";
        const std::string text = travelDestinations().size() > 1 ? hint(controls::Action::Map) + " - TRAVEL    " + getUp : getUp;
        hud::drawCentred(canvas, text, HALF_W, 168.f, hud::GREY);
    }

    // A timed run: the time going, at the top; once it's over, how it went.
    if (screen == Screen::Playing && (timedRun || runShown > 0.f)) {
        const std::string shown = timedRun ? regions::name(timedRun->route) + "  " + hud::formatTime(timedRun->time) : runText;
        const float alpha = timedRun ? 1.f : std::min(1.f, runShown);
        hud::drawCentred(canvas, shown, HALF_W, 4.f, hud::withAlpha(timedRun ? hud::WHITE : hud::GOLD, static_cast<sf::Uint8>(255.f * alpha)));
    }

    // A note for a moment (saved, or how many gems now), and the gem count while paused.
    const float noteY = settings.showTimer ? 18.f : 4.f;
    if (screen == Screen::Paused && gemCount() > 0) {
        hud::drawText(canvas, gemTotal(), {4.f, noteY}, hud::CYAN);
    } else if (noticeTimer > 0.f) {
        const float alpha = std::min({1.f, (NOTICE_TIME - noticeTimer) * 6.f, noticeTimer});
        hud::drawText(canvas, notice, {4.f, noteY}, hud::withAlpha(hud::CYAN, static_cast<sf::Uint8>(255.f * alpha)));
    }

    // Pause button in the top right corner.
    const sf::FloatRect button = pauseButton();
    const bool hovered = screen == Screen::Playing && !input.usingPad() && button.contains(input.mousePosition());
    const sf::Color barColor = hovered ? hud::WHITE : hud::GREY;
    for (float x : {button.left + 3.f, button.left + 7.f}) {
        hud::fillRect(canvas, {x + 1.f, button.top + 4.f, 2.f, 6.f}, sf::Color(0, 0, 0, 160));
        hud::fillRect(canvas, {x, button.top + 3.f, 2.f, 6.f}, barColor);
    }

    if (titleTimer > 0.f && messageTimer <= 0.f && screen == Screen::Playing) {
        // A new place's name, quietly: fading in, a line drawing out under it, fading away.
        const float shown = TITLE_TIME - titleTimer;
        const float alpha = std::min({1.f, shown * 1.5f, titleTimer * 0.8f});
        const std::string name = hud::upper(levels[levelIndex].title);
        hud::drawCentred(canvas, name, HALF_W, 24.f, hud::withAlpha(hud::WHITE, static_cast<sf::Uint8>(220.f * alpha)));
        const float width = std::floor((hud::textWidth(name) + 20.f) * std::min(1.f, shown * 1.2f));
        hud::fillRect(canvas, {std::floor(HALF_W - width * 0.5f), 34.f, width, 1.f}, hud::withAlpha(hud::GREY, static_cast<sf::Uint8>(150.f * alpha)));
    }
    if (messageTimer > 0.f && screen == Screen::Playing) {
        float alpha = std::min({1.f, (MESSAGE_TIME - messageTimer) * 4.f, messageTimer});
        auto a = static_cast<sf::Uint8>(255.f * alpha);
        hud::drawCentred(canvas, messageTitle, HALF_W, 34.f, hud::withAlpha(hud::GOLD, a), 2.f);
        hud::drawCentred(canvas, messageText, HALF_W, 52.f, hud::withAlpha(hud::WHITE, a));
    }
}
