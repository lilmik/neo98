#!/usr/bin/python3
"""Read Neo98's own preview without sharing the QEMU monitor or sending input."""
from pathlib import Path
import sys, os, time, gi
gi.require_version('Gtk', '3.0')
from gi.repository import Gtk, GLib, GdkPixbuf
folder=Path(sys.argv[1])
screen=folder/'live-screen.ppm'
disk=folder/'disk.raw'
state=folder/'state.json'
status_file=folder/'preview-status'
window=Gtk.Window(title="Neo98 · Windows 98 SE 简体中文版 · 安装实况")
window.set_default_size(880,710)
window.set_position(Gtk.WindowPosition.CENTER)
window.connect("destroy", Gtk.main_quit)
box=Gtk.Box(orientation=Gtk.Orientation.VERTICAL,spacing=6)
window.add(box)
pic=Gtk.Image()
view=Gtk.Frame()
view.add(pic)
box.pack_start(view,True,True,0)
status=Gtk.Label(label='正在连接安装画面…')
status.set_margin_bottom(8)
box.pack_start(status,False,False,0)
last=None
def update():
    global last
    try:
        if state.exists():
            status.set_text('Windows 安装完成，正在准备 Neo98 的 C 盘。可以关闭此窗口。')
            return False
        if status_file.exists():
            msg=status_file.read_text().strip()
            if msg.startswith('!'):
                pic.clear()
                status.set_text(msg[1:])
                return True
        else: msg='正在安装'
        stamp=screen.stat().st_mtime_ns
        w,h=view.get_allocated_width()-4,view.get_allocated_height()-4
        if w>100 and h>100 and (stamp,w,h)!=last:
            data=screen.read_bytes()
            header, size, vmax, payload=data.split(b'\n',3)
            width,height=map(int,size.split())
            if header!=b'P6' or vmax!=b'255' or len(payload)!=width*height*3: return True
            pix=GdkPixbuf.Pixbuf.new_from_bytes(GLib.Bytes.new(payload),GdkPixbuf.Colorspace.RGB,False,8,width,height,3*width)
            scale=min(w/width,h/height)
            pic.set_from_pixbuf(pix.scale_simple(int(width*scale),int(height*scale),GdkPixbuf.InterpType.BILINEAR))
            last=(stamp,w,h)
        if time.time()-stamp/1e9>8: msg='等待新画面'
        status.set_text(f'{msg}　·　虚拟盘占用 {disk.stat().st_blocks//2048} MiB　·　只读预览，关闭不影响安装')
    except (OSError, ValueError, GLib.Error):
        status.set_text('等待安装画面　·　关闭不影响安装')
    return True
GLib.timeout_add(350,update)
window.show_all()
window.present()
Gtk.main()
