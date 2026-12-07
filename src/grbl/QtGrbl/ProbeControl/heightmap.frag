// Do NOT declare uniforms here.
VARYING vec3 pos;

void MAIN()
{
    // Sample the same heightMap defined in QML
    float h = texture(heightMap, UV0).r;

    // Map 0.0-1.0 to Blue-Red
    vec3 blue = vec3(0.0, 0.0, 1.0);
    vec3 red = vec3(1.0, 0.0, 0.0);

    // Mix based on height
    vec3 color = mix(blue, red, clamp(h, 0.0, 1.0));

    BASE_COLOR = vec4(color, 1.0);
}
