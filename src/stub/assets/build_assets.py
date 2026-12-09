"""Rebuild the checked-in Win32 assets. Requires Python + Pillow + NumPy + FFmpeg.
Usage: python build_assets.py Leather032_1K-JPG.zip fire_crackling-preview.mp3
Input sources and hashes are in launcher/ASSET-CREDITS.txt. No tool is needed at build/run time.
"""
import io
import math
from pathlib import Path
import subprocess
import sys
import zipfile

import numpy as np
from PIL import Image, ImageDraw, ImageOps

OUT = Path(__file__).resolve().parent
S = 2


def backdrop(archive):
    with zipfile.ZipFile(archive) as z:
        color = z.read('Leather032_1K-JPG_Color.jpg')
    with Image.open(io.BytesIO(color)) as original:
        leather = ImageOps.autocontrast(original.convert('L').crop((64, 170, 964, 711)), cutoff=2)
    w, h = 790*S, 475*S
    grain = np.asarray(leather.resize((w, h), Image.Resampling.LANCZOS), dtype=np.float32) / 255
    y, x = np.ogrid[:h, :w]
    glow = np.exp(-((x-450*S)/(280*S))**2 - ((y-20*S)/(145*S))**2)
    img = Image.fromarray(np.clip(np.stack((17 + grain*29 + glow*25,
                                           12 + grain*18 + glow*10,
                                           14 + grain*17 + glow*4), axis=-1), 0, 255).astype('uint8'))
    d = ImageDraw.Draw(img)

    def line(points, color, width=1):
        d.line([(a*S, b*S) for a, b in points], fill=color, width=width*S)

    def clipped(x0, y0, x1, y1, c):
        return [(x0+c,y0),(x1-c,y0),(x1,y0+c),(x1,y1-c),(x1-c,y1),
                (x0+c,y1),(x0,y1-c),(x0,y0+c)]

    def panel(x0, y0, x1, y1, c):
        for i, color in enumerate(('#100b0b', '#7b5940', '#3c2a24')):
            pts = clipped(x0+i,y0+i,x1-i,y1-i,max(1,c-i))
            if i == 2:
                d.polygon([(a*S,b*S) for a,b in pts], fill=(25,23,25))
            line(pts+[pts[0]], color)
        line([(x0+c+2,y0+2),(x0+c+43,y0+2)], '#a17a52')
        line([(x1-c-42,y1-2),(x1-c-2,y1-2)], '#523a2a')

    for rect in ((223,99,775,264,8), (223,269,495,464,8), (501,269,775,464,8)):
        panel(*rect)
    # Wrought brass frame: the highlight is inset, not a bright UI outline.
    for inset, color in ((1,'#100909'),(3,'#5d3d2a'),(4,'#986b45'),(6,'#472e23'),(8,'#2e211d')):
        pts = clipped(inset,inset,789-inset,474-inset,11-inset)
        line(pts+[pts[0]],color)
    line([(13,82),(777,82)], '#53392c')
    line([(9,84),(781,84)], '#a0784b')
    line([(9,85),(781,85)], '#5d3c29')
    line([(10,87),(779,87)], '#100c0d')
    line([(208,86),(208,466)], '#120d0e')
    line([(210,86),(210,466)], '#735136')
    line([(212,88),(212,465)], '#3f2b21')
    line([(23,134),(185,134)], '#6e4e37')
    line([(23,407),(188,407)], '#6e4e37')
    for cx, cy in ((16,14),(773,14),(16,459),(773,459),(210,84),(210,460)):
        d.ellipse(((cx-3)*S,(cy-3)*S,(cx+3)*S,(cy+3)*S),fill='#180f0c',outline='#986c48',width=S)
        line([(cx-1,cy+1),(cx+1,cy-1)], '#dcad77')
    # Pressed corners on the outer frame, with an inset diamond at each joint.
    for cx, cy, dx, dy in ((12,10,1,1),(777,10,-1,1),(12,464,1,-1),(777,464,-1,-1)):
        line([(cx,cy+14*dy),(cx,cy+7*dy),(cx+7*dx,cy),(cx+16*dx,cy)], '#c39764')
    img.save(OUT/'lodge.bmp')


def crest():
    factor = 4
    img = Image.new('RGBA',(256*factor,256*factor))
    d = ImageDraw.Draw(img)

    def polygon(points, color):
        d.polygon([(a*factor,b*factor) for a,b in points],fill=color)

    shield = [(128,9),(235,40),(229,151),(205,195),(128,249),(51,195),(27,151),(21,40)]
    for k, col in ((1.0,'#171016'),(.96,'#926344'),(.91,'#ecc990'),(.84,'#593722'),(.78,'#211a20')):
        polygon([(128+(a-128)*k,125+(b-125)*k) for a,b in shield],col)
    polygon([(128,42),(202,64),(195,141),(179,174),(128,211),(75,175),(61,142),(54,64)], '#542a29')
    polygon([(48,89),(79,89),(114,155),(129,123),(143,123),(112,188)],'#e2b87b')
    polygon([(129,81),(147,81),(147,117),(177,117),(177,81),(195,81),(195,168),(177,168),
             (177,134),(147,134),(147,168),(129,168)],'#ffe4aa')
    polygon([(128,53),(137,62),(128,71),(119,62)],'#ecc990')
    img = img.resize((256,256),Image.Resampling.LANCZOS)
    img.save(OUT/'gabriel.ico', sizes=[(s,s) for s in (16,20,24,32,40,48,64,128,256)], bitmap_format='bmp')


def fireplace(recording):
    rate = 24000
    count = 32 * rate
    overlap = rate * 2
    pcm = subprocess.check_output([
        'ffmpeg','-hide_banner','-v','error','-ss','7','-i',str(recording),'-t','34',
        '-af','highpass=f=65,lowpass=f=10000','-ar',str(rate),'-ac','1','-f','s16le','-'])
    x = np.frombuffer(pcm, dtype='<i2').astype(np.float64)
    if len(x) != count + overlap:
        raise ValueError('Expected a full 34-second excerpt')
    # Continue the tail through the loop boundary, then blend to the original head.
    a = (1 - np.cos(np.linspace(0, math.pi, overlap))) * .5
    x[:overlap] = x[count:] * (1-a) + x[:overlap] * a
    x = x[:count]
    x -= x.mean()
    x *= 360 / np.sqrt(np.mean(x*x))
    x = 6800 * np.tanh(x / 6800)  # keep individual snaps above the bed, below clipping
    samples = np.round(x - x.mean()).astype('<i2')
    (OUT/'fireplace.pcm').write_bytes(samples.tobytes())


if __name__ == '__main__':
    backdrop(Path(sys.argv[1]))
    crest()
    fireplace(Path(sys.argv[2]))
