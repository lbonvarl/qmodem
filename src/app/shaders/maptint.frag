#version 440
// Recolours raster map tiles into the active theme: luminance is mapped onto
// a ramp from `low` (map background) to `high` (roads, labels). For dark
// themes the luminance is inverted so land becomes the dark surface.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 lowColor;
    vec4 highColor;
    vec4 waterColor;
    float invert;
    float strength;
};
layout(binding = 1) uniform sampler2D source;

void main()
{
    vec4 c = texture(source, qt_TexCoord0);
    float l = dot(c.rgb, vec3(0.299, 0.587, 0.114));
    l = mix(l, 1.0 - l, invert);
    // Inverted (dark) tiles cluster near 0: stretch that end so land, roads
    // and buildings stay distinguishable.
    float hi = mix(0.95, 0.45, invert);
    vec3 ramp = mix(lowColor.rgb, highColor.rgb, smoothstep(0.0, hi, l));
    // OSM water is distinctly blue: keep it recognisable with the theme blue.
    float blueness = clamp((c.b - max(c.r, c.g)) * 4.0, 0.0, 1.0);
    ramp = mix(ramp, waterColor.rgb, blueness * 0.65);
    fragColor = vec4(mix(c.rgb, ramp, strength), 1.0) * c.a * qt_Opacity;
}
