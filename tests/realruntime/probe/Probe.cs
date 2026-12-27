using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.Loader;

namespace Doorstop
{
    public static class Entrypoint
    {
        public static void Start()
        {
            AssemblyLoadContext.Default.Resolving += Resolve;
            Run();
        }

        private static Assembly Resolve(AssemblyLoadContext context, AssemblyName assemblyName)
        {
            if (assemblyName.Name != "BhDependency")
            {
                return null;
            }

            var libDir = Path.GetDirectoryName(typeof(Entrypoint).Assembly.Location)!;
            return context.LoadFromAssemblyPath(Path.Combine(libDir, "BhDependency.dll"));
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        private static void Run()
        {
            BhProbe.Probe.Seen = BhDependency.Marker.Which();
        }
    }
}

namespace BhProbe
{
    public static class Probe
    {
        internal static int Seen;

        public static int Which() => Seen;
    }
}
