#include "PostFx.h"

namespace
{
    // What's bright enough to glow: the brightest of its colours, so a cyan mushroom or an orange
    // fire glows as well as something white, fading in rather than cut off.
    const char* BRIGHT = R"(
uniform sampler2D source;
void main()
{
    vec4 c = texture2D(source, gl_TexCoord[0].xy);
    float level = max(c.r, max(c.g, c.b));
    gl_FragColor = vec4(c.rgb * smoothstep(0.58, 1.0, level), 1.0);
}
)";

    // A gaussian blur along `direction` (a texel's step), nine taps for the price of five: the
    // texture is smooth, so each tap between two texels is both of them.
    const char* BLUR = R"(
uniform sampler2D source;
uniform vec2 direction;
void main()
{
    vec2 uv = gl_TexCoord[0].xy;
    vec4 sum = texture2D(source, uv) * 0.2270270270;
    sum += (texture2D(source, uv + direction * 1.3846153846) + texture2D(source, uv - direction * 1.3846153846)) * 0.3162162162;
    sum += (texture2D(source, uv + direction * 3.2307692308) + texture2D(source, uv - direction * 3.2307692308)) * 0.0702702703;
    gl_FragColor = sum;
}
)";

    // The glow added on, then the grade: a little more colour, shadows a touch bluer and lights a
    // touch warmer, and a gentle S-curve so the darks are deeper and the lights brighter.
    const char* GRADE = R"(
uniform sampler2D scene;
uniform sampler2D bloom;
uniform float strength;
void main()
{
    vec2 uv = gl_TexCoord[0].xy;
    vec3 c = texture2D(scene, uv).rgb + texture2D(bloom, uv).rgb * strength;
    float light = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(vec3(light), c, 1.12);
    c += vec3(-0.010, 0.0, 0.018) * (1.0 - light) + vec3(0.018, 0.008, -0.012) * light;
    c = clamp(c, 0.0, 1.0);
    c = mix(c, c * c * (3.0 - 2.0 * c), 0.22);
    gl_FragColor = vec4(c, 1.0);
}
)";

    constexpr float BLOOM_STRENGTH = 0.85f;
}

bool PostFx::available()
{
    if (state == State::Unloaded) state = load() ? State::Ready : State::Failed;
    return state == State::Ready;
}

bool PostFx::load()
{
    if (!sf::Shader::isAvailable()) return false;
    return bright.loadFromMemory(BRIGHT, sf::Shader::Fragment) && blur.loadFromMemory(BLUR, sf::Shader::Fragment) &&
           grade.loadFromMemory(GRADE, sf::Shader::Fragment);
}

void PostFx::apply(sf::RenderTexture& canvas)
{
    if (!available()) return;
    const sf::Vector2u size = canvas.getSize();
    const sf::Vector2u halfSize(size.x / 2, size.y / 2);
    if (graded.getSize() != size) {
        if (!graded.create(size.x, size.y)) return;
        for (sf::RenderTexture& h : half) {
            if (!h.create(halfSize.x, halfSize.y)) return;
            h.setSmooth(true);
        }
    }

    // The bright parts, at half the size.
    sf::Sprite scene(canvas.getTexture());
    scene.setScale(0.5f, 0.5f);
    bright.setUniform("source", sf::Shader::CurrentTexture);
    half[0].clear(sf::Color::Black);
    half[0].draw(scene, &bright);
    half[0].display();

    // Blurred across and down, twice, the second time wider.
    blur.setUniform("source", sf::Shader::CurrentTexture);
    const sf::Vector2f texel(1.f / static_cast<float>(halfSize.x), 1.f / static_cast<float>(halfSize.y));
    for (float reach : {1.f, 2.f}) {
        for (int pass = 0; pass < 2; ++pass) {
            sf::RenderTexture& from = half[pass], &to = half[1 - pass];
            blur.setUniform("direction", pass == 0 ? sf::Vector2f(texel.x * reach, 0.f) : sf::Vector2f(0.f, texel.y * reach));
            to.clear(sf::Color::Black);
            to.draw(sf::Sprite(from.getTexture()), &blur);
            to.display();
        }
    }

    // Glow and grade, and back onto the canvas.
    grade.setUniform("scene", sf::Shader::CurrentTexture);
    grade.setUniform("bloom", half[0].getTexture());
    grade.setUniform("strength", BLOOM_STRENGTH);
    graded.clear();
    graded.draw(sf::Sprite(canvas.getTexture()), &grade);
    graded.display();
    canvas.draw(sf::Sprite(graded.getTexture()), sf::BlendNone);
}
