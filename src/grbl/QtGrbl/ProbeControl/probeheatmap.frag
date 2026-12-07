VARYING float surfaceHeight;
VARYING vec2 gridPosition;

void MAIN()
{
    // Map interpolated height, rather than interpolated RGB, to the legend.
    float t = clamp(surfaceHeight, 0.0, 1.0);
    vec3 color;
    if (t <= 0.25) color = vec3(0.0, t * 4.0, 1.0);
    else if (t <= 0.5) color = vec3(0.0, 1.0, 2.0 - t * 4.0);
    else if (t <= 0.75) color = vec3(t * 4.0 - 2.0, 1.0, 0.0);
    else color = vec3(1.0, 4.0 - t * 4.0, 0.0);

    // Draw only the measured rows and columns, with a pixel-sized soft edge.
    vec2 distanceToLine = abs(fract(gridPosition + 0.5) - 0.5);
    vec2 pixelWidth = max(fwidth(gridPosition), vec2(0.000001));
    vec2 away = smoothstep(vec2(0.0), pixelWidth, distanceToLine);
    float line = showGrid ? 1.0 - min(away.x, away.y) : 0.0;
    FRAGCOLOR = vec4(mix(color, vec3(0.08, 0.11, 0.15), line * 0.8), 1.0);
}
