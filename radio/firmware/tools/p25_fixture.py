#!/usr/bin/env python3
"""Offline LVGL test data only. Invented lines, no geographic meaning."""
from pathlib import Path
import math, json, subprocess, sys
def roads():
    lines=[]
    add=lambda kind,*points:lines.append([kind,*points])
    for i in range(-19,20):
        x=i*15+7; y=i*13-4
        if i%4!=0:
            add('residential',(x+7,-190),(x,-18),(x-3,104),(x+31,190))
            if i%3: add('residential',(-270,y+7),(-77,y),(109,y-2),(256,y-9))
        else:
            add('secondary',(x+13,-205),(x,24),(x-9,173))
            add('secondary',(-310,y+10),(-95,y),(80,y-4),(362,y-13))
    add('river',*[(-280+4*i,64+31*math.sin(i/15)+15*math.cos(i/8)-0.25*i) for i in range(145)])
    for d in (0,3):
        add('river',*[(-280+4*i,67+d+31*math.sin(i/15)+15*math.cos(i/8)-0.25*i) for i in range(145)])
    for dx in (0,2):
        add('primary',(-310,-42+dx),(-220,-40+dx),(-171,-8+dx),(-40,-9+dx),(40,-14+dx),(100,-11+dx),(310,-17+dx))
        add('motorway',(-163+dx,-165),(-115+dx,-91),(-99+dx,-1),(-44+dx,35),(118+dx,75),(202+dx,131))
    add('primary',(98,-197),(53,-99),(60,101),(97,185))
    add('trunk',(-149,-39),(-111,-71),(60,-78),(117,-77),(150,-54),(144,63),(121,91),(-98,100),(-153,62),(-149,-39))
    return lines
def make(directory,program):
    directory.mkdir(parents=True,exist_ok=True)
    data=roads()
    nodes=[];ways=[]
    for i,(tag,*points) in enumerate(data):
        ways.append('<way id="%d">'%(30000+i))
        for x,y in points:
            lat=40-y*30/111195
            lon=116+x*30/(111195*math.cos(math.radians(40)))
            index=len(nodes)+1
            nodes.append('<node id="%d" lat="%.7f" lon="%.7f"/>'%(index,lat,lon))
            ways.append('<nd ref="%d"/>'%index)
        ways.append('<tag k="%s" v="%s"/></way>'%('waterway' if tag=='river' else 'highway',tag))
    xml=directory/'mock.osm'
    xml.write_text('\n'.join(['<osm version="0.6">',*nodes,*ways,'</osm>']))
    (directory/'roads.json').write_text(json.dumps(data,separators=(',',':')))
    out=directory/'DEMO.O7M'
    subprocess.run([program,xml,out,'40','116','20'],check=True)
    return out
if __name__=='__main__':
    make(Path(sys.argv[1]),Path(__file__).resolve().parents[2]/'target/release/mapbake')
