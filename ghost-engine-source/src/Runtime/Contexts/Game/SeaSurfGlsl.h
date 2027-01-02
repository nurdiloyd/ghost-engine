#pragma once

// THE SEA'S SURF (EnvironmentSpec::seaSurfMetres): the foam that washes up the
// shore of a heightfield's island and draws back, and the glints that wander
// the water (seaGlints). Part of the sea's own pass (SceneRendererPost.cpp),
// which splices it, after HeightfieldGlsl::SidesSource(), before its shader.
//
// The shore is the heightfield's own: where the face that falls from its side
// meets the sea's level, told from how high the sand stands at the side, so a
// side dug away has its water's edge, and its foam, that much nearer. All of
// it is laid on the world and not on the picture, so it stays where it lies
// as the camera turns, and its time is the sea's, in whole waves an hour, so
// nothing jumps as that hour turns over.
namespace SeaSurfGlsl
{
    inline const char* Source()
    {
        return R"GLSL(
uniform float u_level;
uniform float u_phase;
// How far a wave washes up the shore, metres, 0 for no surf; and how long one
// takes, seconds.
uniform float u_surfMetres;
uniform float u_surfSeconds;

float SeaHash(vec2 cell)
{
    return fract(sin(dot(cell, vec2(127.1, 311.7))) * 43758.5453);
}

float SeaNoise(vec2 point)
{
    vec2 cell = floor(point);
    vec2 within = point - cell;
    vec2 blend = within * within * (3.0 - 2.0 * within);
    return mix(mix(SeaHash(cell), SeaHash(cell + vec2(1.0, 0.0)), blend.x),
               mix(SeaHash(cell + vec2(0.0, 1.0)), SeaHash(cell + vec2(1.0, 1.0)), blend.x), blend.y);
}

// Where a place lies from the water's edge: metres out from it (under 0 up
// the sand), the nearest point of that edge, and how high the ground stands at
// the place. False where no heightfield has a shore.
bool SurfShoreAt(vec2 place, out float offShore, out vec2 edge, out float ground)
{
    offShore = 1.0e9;
    edge = place;
    ground = -1.0e9;
    vec2 side = HeightfieldSideOf(place);
    vec2 away = place - side;
    float past = length(away);
    if (u_surfMetres <= 0.0 || u_heightfieldBeyond.x < 0.5 || past <= 1.0e-4)
    {
        return false;
    }
    float sideHeight = u_heightfieldLowest + u_heightfieldRange * HeightfieldSampleValue(side);
    // The face's own line down to the level (HeightfieldBeyondHeight).
    float fall = max(u_heightfieldBeyond.z, 1.0e-3);
    float crest = max(u_heightfieldBeyond.w, 1.0e-3);
    float over = max(sideHeight - u_level, 0.0);
    float line = (over > 0.5 * fall * crest) ? over / fall + 0.5 * crest : sqrt(2.0 * crest * over / fall);
    line = max(line, 1.0e-3);
    offShore = past - line;
    edge = side + away / past * line;
    float slope;
    ground = HeightfieldBeyondHeight(sideHeight, past, slope);
    return true;
}

// A hash to a point in the unit square.
vec2 SurfHash(vec2 cell)
{
    return fract(sin(vec2(dot(cell, vec2(127.1, 311.7)), dot(cell, vec2(269.5, 183.3)))) * 43758.5453);
}

// How far a place is from the nearest of the points strewn one a cell, 0 at
// a point to about 0.8 midway between them: foam's round openings.
float SurfOpenings(vec2 place)
{
    vec2 cell = floor(place);
    vec2 within = place - cell;
    float nearest = 4.0;
    for (int down = -1; down <= 1; down++)
    {
        for (int across = -1; across <= 1; across++)
        {
            vec2 toward = vec2(float(across), float(down));
            vec2 apart = toward + 0.15 + 0.7 * SurfHash(cell + toward) - within;
            nearest = min(nearest, dot(apart, apart));
        }
    }
    return sqrt(nearest);
}

// The surf at a place `offShore` metres out from the water's edge (under 0
// up the sand), `edge` the nearest point of that edge: x how much foam lies
// there, y how white it is, z how wet the sand or how much water lies on it
// there, w the shade the foam's lip throws before it. A wave washes up in
// uneven tongues and draws back, each stretch of the shore in its own time;
// its foam is whole at its lip and opens behind it, the more the longer it
// has lain; the next one comes in behind it, faint and broken. `across` and
// `along` are how much of the shore a pixel spans out from the edge and
// along it, in metres: what is smaller gives way to its mean.
vec4 SurfAt(float offShore, vec2 edge, vec2 place, float across, float along)
{
    // Whole waves in the hour the sea's time turns over in.
    float waves = max(floor(3600.0 / u_surfSeconds + 0.5), 1.0);
    float far = smoothstep(1.0, 12.0, along);
    float late = 1.3 * mix(SeaNoise(edge / 19.0), 0.5, far) + 0.35 * mix(SeaNoise(edge / 5.3 + 31.0), 0.5, far);
    float time = u_phase * waves / 3600.0 + late;
    float wave = mod(floor(time), waves);
    float turn = fract(time);
    // Up in a third of its time and slowly back.
    float washed = (turn < 0.34) ? smoothstep(0.0, 0.34, turn) : 1.0 - smoothstep(0.34, 1.0, turn);
    // The tongues, each wave's own.
    vec2 own = edge + vec2(17.3, 9.1) * wave;
    float small = smoothstep(0.4, 2.0, along);
    float tongue = 0.62 * mix(SeaNoise(own / 2.7), 0.5, small) + 0.38 * mix(SeaNoise(own / 1.05 + 7.0), 0.5, small);
    float reach = u_surfMetres * (0.25 + 1.1 * smoothstep(0.15, 0.85, tongue));
    float wobble = 0.16 * (mix(SeaNoise(own / 0.42 + 3.0), 0.5, small) - 0.5) + 0.3 * (tongue - 0.5);
    float lip = 0.35 - reach * washed - wobble * (0.4 + 0.6 * washed);
    float behind = offShore - lip;
    float soft = 0.015 + 0.75 * across;
    // The foam's width, and how open it is: none at the lip, all at its end.
    float width = u_surfMetres * (0.45 + 1.0 * tongue) * mix(0.75, 1.0, washed);
    float age = smoothstep(0.3, 1.0, turn);
    float openness = clamp(behind / width, 0.0, 1.5);
    vec2 carried = place * 1.7 + 1.1 * vec2(SeaNoise(place * 1.9 + wave), SeaNoise(place * 1.9 + wave + 40.0));
    float cells = SurfOpenings(carried + vec2(0.0, 3.7) * wave) + 0.3 * (SeaNoise(place * 5.3 + 3.0 * wave) - 0.5);
    float blur = 0.05 + 0.09 * openness + 1.3 * max(across, along);
    float rare = SeaNoise(place * 0.55 + 23.0 + 5.0 * wave);
    float opened = mix(-0.35, 0.8, openness) + 0.12 * age - 0.45 * smoothstep(0.3, 0.6, rare) * (1.0 - openness);
    float laced = smoothstep(opened - blur, opened + blur, cells);
    float mean = clamp(1.15 - openness, 0.0, 1.0) * mix(1.0, 0.7, age);
    float pattern = mix(laced, mean, smoothstep(0.06, 0.3, max(across, along)));
    float fading = (1.0 - smoothstep(0.6, 1.05, openness)) * mix(1.0, 0.75, openness);
    float foam = smoothstep(-soft, soft, behind) * pattern * fading;
    // How thick it lies: full just behind the lip, thin where it opens.
    float thick = smoothstep(0.0, 0.16, behind + 0.02) * clamp(1.2 - openness, 0.0, 1.0);
    float white = mix(0.86, 1.0, thick);
    // The next wave, coming in from the deep as this one draws back.
    float from = u_surfMetres * 6.5;
    float line = mix(from, 0.45, turn * turn * (3.0 - 2.0 * turn)) + 0.9 * (mix(SeaNoise(edge / 3.1 + 11.0), 0.5, small) - 0.5) +
                 2.4 * (mix(SeaNoise(edge / 11.0 + 5.0), 0.5, far) - 0.5);
    float broken = smoothstep(0.42, 0.7, mix(SeaNoise(edge / 7.0 + vec2(13.1, 3.7) * wave), 0.55, far));
    float lineWidth = u_surfMetres * (0.16 + 0.42 * broken) + across;
    float after = (offShore - line) / lineWidth;
    float crest = smoothstep(-0.25 - soft / lineWidth, 0.1, after) * (1.0 - smoothstep(0.2, 1.3, after));
    float torn = mix(smoothstep(0.25, 0.6, cells - 0.35 * max(after, 0.0) + 0.1), 0.75, smoothstep(0.06, 0.3, max(across, along)));
    float comes = smoothstep(0.08, 0.4, turn) * (1.0 - smoothstep(0.82, 1.0, turn));
    float next = crest * broken * torn * comes * 0.8;
    white = mix(0.92, white, clamp(foam / max(foam + next, 1.0e-4), 0.0, 1.0));
    foam = max(foam, next);
    // The sand it has left is wet a while, and water lies on it behind the lip.
    float most = 0.35 - reach - wobble;
    float wet = smoothstep(most - soft, most + 0.12 + soft, offShore) * smoothstep(0.3, 0.4, turn) * (1.0 - smoothstep(0.55, 0.98, turn));
    float water = smoothstep(-soft, soft, behind);
    float shade = (1.0 - water) * smoothstep(-0.09 - soft, 0.0, behind);
    return vec4(foam, white, max(0.45 * wet, water), shade);
}

// Glints that wander the water: a few soft lens-shaped ones, each coming and
// going in its own time, as many of the picture however far off the water is.
// `outward` and `right` are the view's way along the water and the way across it,
// `metres` how far off it is, `pixel` a pixel's width there.
float SurfGlints(vec2 place, vec2 outward, vec2 right, float metres, float pixel, float flatness)
{
    float octave = log2(max(metres, 4.0) / 9.0);
    float whole = floor(octave);
    float sum = 0.0;
    for (int layer = 0; layer < 2; layer++)
    {
        float level = whole + float(layer);
        float share = (layer == 0) ? 1.0 - (octave - whole) : octave - whole;
        float size = 1.5 * exp2(level);
        // Cells long the way the view foreshortens them.
        vec2 at = place / size;
        vec2 cell = floor(at);
        vec2 seat = SurfHash(cell + 71.0 * level);
        vec2 apart = (at - cell - 0.2 - 0.6 * seat) * size;
        float chance = SeaHash(cell * 1.7 + 13.0 * level);
        // Whole turns in the hour.
        float turns = floor(mix(420.0, 820.0, seat.x));
        float beat = 0.5 + 0.5 * sin(6.2831853 * (u_phase * turns / 3600.0 + chance * 7.0));
        float gathered = smoothstep(0.5, 0.75, SeaNoise(place / (6.0 * size) + 19.0 * level + vec2(u_phase * 0.03, -u_phase * 0.02)));
        float radius = max(0.0034 * size * mix(4.0, 8.0, seat.y), 0.8 * pixel);
        float sideways = dot(apart, right) / (2.6 * radius);
        float away = dot(apart, outward) * flatness / (0.75 * radius);
        float lens = exp(-(sideways * sideways + away * away));
        sum += share * lens * pow(beat, 5.0) * gathered * step(0.35, chance);
    }
    return sum;
}
)GLSL";
    }
}
