// BattleHinge's target assembly. Start binds Assembly-CSharp while it runs, as ModTek's preloader does.
namespace Doorstop
{
    public static class Entrypoint
    {
        public static void Start() => BhProbe.Probe.Seen = Marker.Which();
    }
}

namespace BhProbe
{
    public static class Probe
    {
        internal static int Seen;

        public static int Which() => Seen != 0 ? Seen : Marker.Which();
    }
}
