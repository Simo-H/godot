using Godot;
using System;
using System.Threading;

public partial class CollectionLifetimeTest : Node
{
    private static Godot.Collections.Array Geometry()
    {
        var a = new Godot.Collections.Array();
        a.Resize((int)Mesh.ArrayType.Max);
        a[(int)Mesh.ArrayType.Vertex] = new Vector3[] { Vector3.Zero, Vector3.Up, Vector3.Right };
        return a;
    }

    public override void _Ready()
    {
        // Exercise temporary owners and both generated null collection defaults.
        using var stop = new ManualResetEventSlim(false);
        var collector = new Thread(() =>
        {
            while (!stop.Wait(1))
            {
                GC.Collect(0, GCCollectionMode.Forced, true);
                GC.WaitForPendingFinalizers();
            }
        });
        collector.Start();
        bool ok = true;
        try
        {
            using var mesh = new ArrayMesh();
            for (int i = 0; i < 20000 && ok; ++i)
            {
                mesh.AddSurfaceFromArrays(Mesh.PrimitiveType.Triangles, Geometry());
                ok = mesh.GetSurfaceCount() == 1 && mesh.SurfaceGetArrayLen(0) == 3;
                mesh.ClearSurfaces();
            }
        }
        finally
        {
            stop.Set();
            collector.Join();
        }
        GD.Print(ok ? "GC PASS" : "GC FAIL", " collections=", GC.CollectionCount(0));
        GetTree().Quit(ok ? 0 : 1);
    }
}
