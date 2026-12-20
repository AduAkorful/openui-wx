"""Verify host-approved bitmaps using the installed wxPython renderer."""
import sys

import wx

if len(sys.argv) > 1:
    sys.path.insert(0, sys.argv[1])

from openui_wx import RendererPanel


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def find_frame(window, name):
    """The drawn picture inside an Image, named by its alt text."""
    for child in window.GetChildren():
        if child.GetName() == name:
            return child
    return None


def shows_fallback(window, label):
    for child in window.GetChildren():
        if isinstance(child, wx.StaticText) and child.IsShown() and child.GetLabelText() == label:
            return True
        if shows_fallback(child, label):
            return True
    return False


def three_by_two(window):
    width, height = window.GetSize()
    return window.IsShown() and width > 0 and height == round(width * 2 / 3)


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
    child = find_frame(picture, "Approved")
    require(child is not None and three_by_two(child)
            and not shows_fallback(picture, "Image unavailable: Approved"), "unresolved source was not left pending")
    field.SetValue("Edited")
    require(renderer.append_chunk(session, b'source = "asset:demo"\n') == 0
            and renderer.finish_stream(session) == 0, "media stream failed")
    require(frame.FindWindowByName("openui:picture") is picture and find_frame(picture, "Approved") is child
            and three_by_two(child) and not shows_fallback(picture, "Image unavailable: Approved")
            and shows_fallback(frame.FindWindowByName("openui:blocked"), "Image unavailable: Private")
            and field.GetValue() == "Edited", "approved asset or field lost identity")
    require(("image-unavailable", "blocked") in renderer.diagnostics()
            and not renderer.register_image("asset:late", bitmap), "resource policy failed")
    frame.Destroy()
    app.Yield()
    print("wxPython approved image, fallback, streaming identity and host teardown passed")


if __name__ == "__main__":
    main()
