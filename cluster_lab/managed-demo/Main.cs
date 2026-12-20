using Godot;
using System;

public partial class Main : TextureRect
{
    private readonly ClusterRendererRD gpu = new();
    private readonly Texture2Drd color = new();
    private int body, frame, firstHits;
    private bool running, test;
    private double time;

    public override void _Ready()
    {
        test = Array.Exists(OS.GetCmdlineUserArgs(), a => a == "--test");
        Texture = color;
        Size = new Vector2(960,540);
        gpu.SetOutOfCore(true);
        gpu.SetBudget(16000);
        var box = new BoxMesh { Size = new Vector3(2.5f,1.45f,0.72f), SubdivideWidth=32, SubdivideHeight=20, SubdivideDepth=12 };
        body = gpu.AddMesh(box, Transform3D.Identity, new Color(0.7f,0.32f,0.09f), Colors.Black, 0.24f);
        gpu.SetSurface(body,0.55f,0.6f,0.65f,1);
        var graph = new Godot.Collections.Array {
            new Godot.Collections.Dictionary { {"op", "constant"}, {"value", new Color(0.24f,0,0)} },
            new Godot.Collections.Dictionary { {"op", "roughness"}, {"a", 3} }
        };
        gpu.SetFeatures(15);
        if (!gpu.SetShadowCapacity(4096) ||
            !gpu.SetRayShader(body, "if (reflection) radiance += material.color.rgb * 0.08;") ||
            !gpu.SetGraph(body, graph)) { GetTree().Quit(2); return; }
        var ground = new BoxMesh { Size = new Vector3(10,0.2f,10) };
        gpu.AddMesh(ground,new Transform3D(Basis.Identity,new Vector3(0,-1.4f,0)),new Color(0.48f,0.5f,0.58f),Colors.Black,0.38f);
        gpu.SetLiveBudget(1500000, 12, 0);
        if (test && gpu.AddSurfaceSlot(1024) < 0) {
            GetTree().Quit(1);
            return;
        }
        RenderingServer.CallOnRenderThread(Callable.From(Start));
    }

    private void Start()
    {
        running = gpu.Initialize(new Vector2I(960,540));
        if (!running) { Callable.From(() => GetTree().Quit(1)).CallDeferred(); return; }
        gpu.SetLights(new Godot.Collections.Array {
            new Godot.Collections.Dictionary {
                {"type",0}, {"position",new Vector3(-2,2,1)}, {"power",new Color(1.2f,5,14)}, {"range",9.0f}
            },
            new Godot.Collections.Dictionary {
                {"type",1}, {"direction",new Vector3(1,-1,-1)}, {"power",new Color(0.4f,0.36f,0.29f)}
            }
        });
    }

    public override void _Process(double delta)
    {
        if (Input.IsActionJustPressed("ui_cancel")) GetTree().Quit();
        time += delta;
        int i = ++frame;
        float angle = test ? (i > 14 && i < 28 ? 1.15f : 0f) : (float)time;
        RenderingServer.CallOnRenderThread(Callable.From(() => DrawScene(i, angle)));
    }

    private void DrawScene(int i, float angle)
    {
        if (!running) return;
        var transform = new Transform3D(new Basis(Vector3.Up,angle) * new Basis(Vector3.Right,0.24f),Vector3.Zero);
        gpu.SetInstanceTransform(body,transform);
        var rid = gpu.Render(new Transform3D(Basis.Identity,new Vector3(0,0,4.2f)),52,0.15f,new Vector3(2,2.1f,2),new Color(12,7,4),1);
        if (i == 1) color.TextureRdRid = rid;
        if (!test || (i != 12 && i != 24 && i != 40)) return;
        var c = gpu.Counters();
        GD.Print($"C# frame={i} vertices={c[0]} reflections={c[7]} archive_bytes={c[27]} ray_triangles={c[25]} input={c[26]} graph_nodes={c[31]}");
        if (i==12) firstHits = c[7];
        if (i==24)
        {
            var data = RenderingServer.GetRenderingDevice().TextureGetData(rid,0);
            Image.CreateFromData(960,540,false,Image.Format.Rgba8,data).SavePng("res://managed.png");
        }
        bool ok = c[106]==1500000 && c[25]==c[92]+1024 && c[94]==0 && c[31]==2 && c[0]>0 && c[7]>0 && c[27]>0 && (i==24 ? firstHits!=c[7] : firstHits==c[7]);
        if (!ok || i==40) {
            GD.Print(ok ? "CSHARP PASS" : "CSHARP FAIL");
            Callable.From(() => GetTree().Quit(ok ? 0 : 2)).CallDeferred();
        }
    }

    public override void _ExitTree()
    {
        color.TextureRdRid = default;
        RenderingServer.CallOnRenderThread(Callable.From(gpu.Release));
    }
}
