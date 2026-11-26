#pragma once

#include <SFML/Graphics.hpp>

// What's done to the picture of the world once it's drawn, before the HUD goes over it: what's
// bright glows out softly over what's round it (bloom), and the colours are graded a little: the
// shadows cooler, the lights warmer, a touch more colour. Without shaders (or turned off in
// OPTIONS) the picture is left as it is.
class PostFx
{
public:
    // Whether it can be done here: shaders need a graphics card that has them.
    bool available();
    // `canvas` must be displayed already; it's drawn over with the finished picture.
    void apply(sf::RenderTexture& canvas);

private:
    bool load();

    enum class State { Unloaded, Ready, Failed };
    State state = State::Unloaded;
    sf::Shader bright, blur, grade;
    sf::RenderTexture half[2]; // the bright parts, at half the size, blurred back and forth
    sf::RenderTexture graded;  // the finished picture, before it's copied back
};
