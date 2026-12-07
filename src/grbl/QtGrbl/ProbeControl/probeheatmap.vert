VARYING float surfaceHeight;
VARYING vec2 gridPosition;

void MAIN()
{
    surfaceHeight = UV0.x;
    gridPosition = UV1;
    POSITION = MODELVIEWPROJECTION_MATRIX * vec4(VERTEX, 1.0);
}
