// Stands in for Assembly-CSharp. It is built twice: the player's original, and ModTek's rewritten copy (-p:Shimmed=true).
public static class Marker
{
#if SHIMMED
    public static int Which() => 2;
#else
    public static int Which() => 1;
#endif
}
