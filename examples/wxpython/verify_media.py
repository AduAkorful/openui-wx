"""Verify host-approved bitmaps using the installed wxPython renderer."""
import sys

import wx

if len(sys.argv) > 1:
    sys.path.insert(0, sys.argv[1])

from openui_wx import RendererPanel


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def find_bitmap(window):
    for child in window.GetChildren():
        if isinstance(child, wx.StaticBitmap):
            return child
        found = find_bitmap(child)
        if found is not None:
            return found
    return None


def main():
    app = wx.App(False)
    frame = wx.Frame(None, size=(600, 500))
    renderer = RendererPanel(frame)
    layout = wx.BoxSizer(wx.VERTICAL)
    layout.Add(renderer, 1, wx.EXPAND)
    frame.SetSizer(layout)
    image = wx.Image(80, 40)
    image.SetRGB(wx.Rect(0, 0, 80, 40), 38, 125, 205)
    bitmap = wx.Bitmap(image)
    require(renderer.register_image("asset:demo", bitmap), "approved bitmap rejected")
    require(not renderer.register_image("asset:demo", bitmap), "duplicate bitmap accepted")
    frame.Show()
    session = renderer.begin_stream()
    require(renderer.append_chunk(session, b'root = Stack([field, picture, blocked])\nfield = Input("name", "Name")\npicture = Image("Approved", source)\nblocked = Image("Private", "file:///private.png")\n') == 0,
            "failed to begin media fixture")
    app.Yield()
    picture = frame.FindWindowByName("openui:picture")
    field = frame.FindWindowByName("openui:field")
    require(picture is not None and field is not None, "native controls absent")
    child = find_bitmap(picture)
    require(child is not None and not child.IsShown(), "unresolved source drew a bitmap")
    field.SetValue("Edited")
    require(renderer.append_chunk(session, b'source = "asset:demo"\n') == 0
            and renderer.finish_stream(session) == 0, "media stream failed")
    require(frame.FindWindowByName("openui:picture") is picture and find_bitmap(picture) is child
            and child.IsShown() and child.GetBitmap().GetSize() == wx.Size(80, 40)
            and field.GetValue() == "Edited", "approved asset or field lost identity")
    require(("image-unavailable", "blocked") in renderer.diagnostics()
            and not renderer.register_image("asset:late", bitmap), "resource policy failed")
    frame.Destroy()
    app.Yield()
    print("wxPython approved image, fallback, streaming identity and host teardown passed")


if __name__ == "__main__":
    main()
