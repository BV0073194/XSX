"""Small read-only status window for the QEMU system monitor."""
import tkinter as tk
import threading
from collections import deque

dark="#0b1320"
card="#142236"
text="#eef6ff"
mint="#69ecc1"
blue="#74bcff"
muted="#a7bfd7"


def show(launch,monitor,events):
    root=tk.Tk()
    root.title("XSX-VM   /   Live platform diagnostics")
    root.configure(bg=dark)
    width=372
    height=min(680,root.winfo_screenheight()-100)
    root.geometry(f"{width}x{height}+{max(0,root.winfo_screenwidth()-width-28)}+55")
    root.resizable(False,False)
    root.attributes("-topmost",True)
    root.protocol("WM_DELETE_WINDOW",root.iconify)
    canvas=tk.Canvas(root,bg=dark,width=width,height=height,highlightthickness=0)
    canvas.pack(fill="both",expand=True)
    scale=min(1,height/680)
    def label(x,y,s,size=10,color=text,anchor="nw",bold=False):
        return canvas.create_text(x,int(y*scale),text=s,fill=color,anchor=anchor,
                        font=("Segoe UI",-int(size*scale),"bold" if bold else "normal"))
    def block(x,y,w,h,color):
        canvas.create_rectangle(x,y*scale,x+w,(y+h)*scale,fill=color,outline="")
    def pair(key,y,title,color=text):
        label(28,y,title,14,muted)
        fields[key]=label(344,y,"...",14,color,"ne",True)
    fields={}
    label(24,18,"XSX-VM    /    M16",14,mint,bold=True)
    fields["state"]=label(346,18,"STARTING",14,mint,"ne",True)
    label(24,48,"Windows Server 2025",25,bold=True)
    label(24,86,"Datacenter Evaluation   /   Isolated guest",14,muted)
    block(18,122,336,168,card)
    pair("engine",136,"Accelerator")
    pair("hardware",166,"Processors / RAM")
    pair("cpu",196,"Host CPU cores used")
    pair("time",226,"Session uptime")
    pair("resets",256,"Guest resets")
    label(24,313,"INTERNAL NVME",14,mint,bold=True)
    fields["capacity"]=label(344,313,"...",14,text,"ne",True)
    pair("read",344,"Read",mint)
    pair("write",373,"Written",blue)
    label(26,412,"Read / write throughput    •    60 seconds",13,muted)
    block(24,440,322,94,card)
    for i in range(1,4):
        block(24,440+i*23,322,1,"#24384f")
    fields["scale"]=label(341,441,"",12,muted,"ne")
    label(24,555,"FIRMWARE TRACE",13,mint,bold=True)
    cad_btn=tk.Button(root,text="Ctrl+Alt+Del",bg=card,fg=mint,activebackground="#24384f",
                      activeforeground=text,relief="flat",bd=0,cursor="hand2",
                      font=("Segoe UI",-int(11*scale),"bold"),
                      command=lambda:setattr(events,"send_cad",True))
    canvas.create_window(346,int(552*scale),window=cad_btn,anchor="ne",width=106,height=int(24*scale))
    fields["firmware"]=label(24,580,"Waiting for QEMU",16,text,bold=True)
    label(24,627,"QMP   /   1 s samples   /   No network",13,muted)
    label(24,650,"Shut down from Windows to end the session.",13,muted)
    points=deque(maxlen=61)
    def update(data):
        if isinstance(data,str):
            canvas.itemconfigure(fields["state"],text="CHECK LOG",fill="#ffb275")
            canvas.itemconfigure(fields["firmware"],text=data[-110:],width=320,font=("Segoe UI",-12))
            return
        rates=data["read_rate"]/1048576,data["write_rate"]/1048576
        values=dict(state=data["state"].upper(),engine=data["accelerator"].upper(),
                    hardware=f'{data["cpus"]} vCPU   /   {data["ram"]>>30} GiB',
                    cpu="N/A" if data["host_cores"] is None else f'{data["host_cores"]:.2f}',
                    resets=str(data["resets"]),capacity=f'{data["capacity"]>>30} GiB',
                    firmware=data["firmware"])
        seconds=data["seconds"]
        values["time"]=f"{seconds//3600:02}:{seconds//60%60:02}:{seconds%60:02}"
        for key,rate in zip(("read","write"),rates):
            values[key]=f"{data[key]/1048576:,.1f} MiB    {rate:.1f} MiB/s"
        points.append(rates)
        limit=max(1,max(max(p) for p in points))*1.25
        values["scale"]=f"{limit:.1f} MiB/s"
        canvas.delete("plot")
        for n,color in enumerate((mint,blue)):
            if len(points)>1:
                coords=[(344-(len(points)-i-1)*5.3,(530-85*p[n]/limit)*scale)
                        for i,p in enumerate(points)]
                canvas.create_line(coords,width=2,fill=color,tags="plot")
        for k,v in values.items():
            canvas.itemconfigure(fields[k],text=v)
    root.update()
    vm=launch()
    threading.Thread(target=monitor(vm).run,daemon=True).start()
    def tick():
        while not events.empty():
            update(events.get_nowait())
        if vm.poll() is None:
            root.after(250,tick)
        else:
            canvas.itemconfigure(fields["state"],text="STOPPED")
            root.after(3000,root.destroy)
    root.after(100,tick)
    root.mainloop()
