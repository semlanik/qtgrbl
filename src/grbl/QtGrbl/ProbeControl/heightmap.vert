// Do NOT declare uniforms here. Qt does it for you.
VARYING vec3 pos;

void MAIN()
{
    // Access 'heightMap' and 'heightScale' directly.
    // They must match your QML property names exactly.
    float h = texture(heightMap, UV0).r;

    // Displace the vertex
    VERTEX.z += h * heightScale;

    // Pass to fragment if needed
    pos = VERTEX;
}
