# 깃털x 캐릭터 '깃털이' — 깃털을 사람처럼 그린 2등신 캐릭터 (머리 = 깃털 잎, 몸 = 깃대)
# 프로그램마다 색과 손에 든 물건만 바꿔 씀. 깃털클리너는 민트색 + 빗자루, 깃털 탐색기는 노란색 + 돋보기(렌즈 안에 폴더)
# (깃털클리너 tools/character.py와 같은 그림 — 몸·얼굴·팔은 고치지 말고 소품만 더함)
# 쓰는 법: python3 tools/character.py --res res      → res/app.ico, res/icons/feather-explorer-256.png·128.png
#          python3 tools/character.py <출력 폴더>      → 자세별 그림 (rsvg-convert 필요)
import math, os, subprocess, sys

INK = "#2B3449"

PALETTES = {
    "mint":   dict(head1="#9BEBD0", head2="#41C49C", line="#1F9A77", body="#58D0AA", dark="#2BA982", rachis="#E9FFF7"),
    "pink":   dict(head1="#FFB3CB", head2="#F0648F", line="#C93D6A", body="#F583A6", dark="#D94F7C", rachis="#FFF0F5"),
    "yellow": dict(head1="#FFE08A", head2="#F5B52E", line="#C98A0E", body="#F7C548", dark="#D99A14", rachis="#FFF8E1"),
    "blue":   dict(head1="#B7C9FF", head2="#5F7FF0", line="#3D57D6", body="#7D96F5", dark="#4A64DD", rachis="#F1F4FF"),
}


def rot(cx, cy, ang, pts):
    c, s = math.cos(ang), math.sin(ang)
    return [(cx + x * c - y * s, cy + x * s + y * c) for x, y in pts]


def poly(pts):
    return " ".join(f"{x:.1f},{y:.1f}" for x, y in pts)


def head_path(cx, cy, s=1.0, tilt=-8):
    """깃털 잎 모양 머리 — 둥글고 크게, 끝이 오른쪽 위로 살짝 말리고, 가장자리에 깃가지 홈(V)"""
    ang = math.radians(tilt)
    def P(x, y):
        x, y = x * s, y * s
        return f"{cx + x * math.cos(ang) - y * math.sin(ang):.1f},{cy + x * math.sin(ang) + y * math.cos(ang):.1f}"
    d = (f"M {P(0,132)} "
         f"C {P(-100,132)} {P(-140,80)} {P(-140,22)} "
         f"L {P(-116,6)} L {P(-138,-12)} "
         f"C {P(-134,-58)} {P(-114,-94)} {P(-88,-114)} "
         f"L {P(-64,-104)} L {P(-72,-130)} "
         f"C {P(-46,-150)} {P(-8,-162)} {P(30,-168)} "
         f"C {P(52,-172)} {P(70,-184)} {P(84,-198)} "
         f"C {P(84,-174)} {P(92,-154)} {P(106,-134)} "
         f"C {P(124,-110)} {P(136,-82)} {P(138,-56)} "
         f"L {P(114,-44)} L {P(140,-28)} "
         f"C {P(144,54)} {P(100,132)} {P(0,132)} Z")
    return d, P


def head_marks(p, P, s=1.0):
    out = [f'<path d="M {P(82,-194)} C {P(46,-150)} {P(18,-112)} {P(8,-70)}" fill="none" stroke="{p["rachis"]}" stroke-width="{9*s:.1f}" stroke-linecap="round" opacity=".9"/>']
    for a, b in [((-22, -124), (-78, -104)), ((-4, -98), (-72, -74)), ((52, -132), (104, -110)), ((36, -104), (112, -82))]:
        out.append(f'<path d="M {P(*a)} Q {P((a[0]+b[0])/2, a[1]-10)} {P(*b)}" fill="none" stroke="{p["rachis"]}" stroke-width="{5*s:.1f}" stroke-linecap="round" opacity=".55"/>')
    out.append(f'<path d="M {P(-108,-30)} C {P(-106,-64)} {P(-80,-96)} {P(-46,-114)}" fill="none" stroke="#FFFFFF" stroke-width="{11*s:.1f}" stroke-linecap="round" opacity=".55"/>')
    return "\n".join(out)


def face(cx, cy, s=1.0, mood="happy"):
    out = []
    ex = 50 * s
    for dx in (-ex, ex):
        x, y = cx + dx, cy
        if mood == "sleepy":
            out.append(f'<path d="M {x-18*s:.1f},{y:.1f} Q {x:.1f},{y+15*s:.1f} {x+18*s:.1f},{y:.1f}" fill="none" stroke="{INK}" stroke-width="{7.5*s:.1f}" stroke-linecap="round"/>')
        elif mood == "cheer":
            out.append(f'<path d="M {x-18*s:.1f},{y+6*s:.1f} Q {x:.1f},{y-18*s:.1f} {x+18*s:.1f},{y+6*s:.1f}" fill="none" stroke="{INK}" stroke-width="{8*s:.1f}" stroke-linecap="round"/>')
        else:
            out.append(f'<ellipse cx="{x:.1f}" cy="{y:.1f}" rx="{21*s:.1f}" ry="{26*s:.1f}" fill="{INK}"/>')
            out.append(f'<circle cx="{x+7*s:.1f}" cy="{y-9*s:.1f}" r="{8.5*s:.1f}" fill="#fff"/>')
            out.append(f'<circle cx="{x-7*s:.1f}" cy="{y+10*s:.1f}" r="{4*s:.1f}" fill="#fff" opacity=".9"/>')
    for dx in (-86 * s, 86 * s):
        out.append(f'<ellipse cx="{cx+dx:.1f}" cy="{cy+34*s:.1f}" rx="{22*s:.1f}" ry="{13*s:.1f}" fill="#FF8DA6" opacity=".65"/>')
    my = cy + 32 * s
    if mood == "sleepy":
        out.append(f'<ellipse cx="{cx:.1f}" cy="{my+2*s:.1f}" rx="{8*s:.1f}" ry="{6*s:.1f}" fill="{INK}" opacity=".85"/>')
    elif mood in ("cheer", "clean"):
        out.append(f'<path d="M {cx-15*s:.1f},{my-5*s:.1f} Q {cx:.1f},{my+20*s:.1f} {cx+15*s:.1f},{my-5*s:.1f} Z" fill="#E0566C" stroke="{INK}" stroke-width="{5*s:.1f}" stroke-linejoin="round"/>')
    else:
        out.append(f'<path d="M {cx-13*s:.1f},{my-3*s:.1f} Q {cx-6*s:.1f},{my+8*s:.1f} {cx:.1f},{my:.1f} Q {cx+6*s:.1f},{my+8*s:.1f} {cx+13*s:.1f},{my-3*s:.1f}" fill="none" stroke="{INK}" stroke-width="{6*s:.1f}" stroke-linecap="round" stroke-linejoin="round"/>')
    return "\n".join(out)


def figure(p, cx, cy, s=0.94):
    """머리와 몸을 한 덩어리로 — 테두리는 한 번만 둘러서 이음매가 보이지 않게"""
    hd, P = head_path(cx, cy, s)
    hb = cy + 132 * s                       # 머리 아래 끝
    bx, by, brx, bry = cx + 4, hb + 14, 64, 50  # 몸 (머리 아래에 크게 겹침)
    feet = [(cx - 28, by + 46, 26, 16), (cx + 34, by + 46, 26, 16)]
    shapes_outline = [f'<path d="{hd}"/>', f'<ellipse cx="{bx}" cy="{by}" rx="{brx}" ry="{bry}"/>'] + \
                     [f'<ellipse cx="{x}" cy="{y}" rx="{rx}" ry="{ry}"/>' for x, y, rx, ry in feet]
    out = [f'<g fill="{p["line"]}" stroke="{p["line"]}" stroke-width="15" stroke-linejoin="round">' + "".join(shapes_outline) + '</g>']
    out += [f'<ellipse cx="{x}" cy="{y}" rx="{rx}" ry="{ry}" fill="{p["dark"]}"/>' for x, y, rx, ry in feet]
    out.append(f'<ellipse cx="{bx}" cy="{by}" rx="{brx}" ry="{bry}" fill="{p["head2"]}"/>')
    out.append(f'<path d="{hd}" fill="url(#hg)"/>')
    out.append(f'<ellipse cx="{bx}" cy="{by+16}" rx="{brx*0.55:.1f}" ry="{bry*0.42:.1f}" fill="#FFFFFF" opacity=".18"/>')
    out.append(head_marks(p, P, s))
    return "\n".join(out), (bx, by, brx, bry), P


def arm(p, x1, y1, x2, y2):
    """짧고 통통한 팔 — 끝은 동그란 손"""
    return (f'<path d="M {x1:.1f},{y1:.1f} L {x2:.1f},{y2:.1f}" stroke="{p["line"]}" stroke-width="30" stroke-linecap="round"/>'
            f'<path d="M {x1:.1f},{y1:.1f} L {x2:.1f},{y2:.1f}" stroke="{p["head2"]}" stroke-width="18" stroke-linecap="round"/>'
            f'<circle cx="{x2:.1f}" cy="{y2:.1f}" r="15" fill="{p["head2"]}" stroke="{p["line"]}" stroke-width="6"/>')


def sparkle(x, y, r, color="#FFC83D"):
    pts = []
    for i in range(8):
        a = math.pi / 4 * i - math.pi / 2
        rr = r if i % 2 == 0 else r * 0.32
        pts.append((x + rr * math.cos(a), y + rr * math.sin(a)))
    return f'<polygon points="{poly(pts)}" fill="{color}"/>'


def broom(x0, y0, x1, y1):
    """빗자루 — (x0,y0) 손잡이 끝 → (x1,y1) 묶음 시작, 그 뒤로 솔"""
    ang = math.atan2(y1 - y0, x1 - x0)
    out = [f'<path d="M {x0:.1f},{y0:.1f} L {x1:.1f},{y1:.1f}" stroke="#8A5A33" stroke-width="16" stroke-linecap="round"/>',
           f'<path d="M {x0:.1f},{y0:.1f} L {x1:.1f},{y1:.1f}" stroke="#B9824F" stroke-width="8" stroke-linecap="round"/>']
    bristle = rot(x1, y1, ang, [(10, -20), (86, -40), (98, -14), (100, 14), (88, 42), (10, 20)])
    out.append(f'<polygon points="{poly(bristle)}" fill="#F6C54E" stroke="#C98A0E" stroke-width="6" stroke-linejoin="round"/>')
    for v in (-22, -8, 6, 20):
        a, b = rot(x1, y1, ang, [(28, v * 0.6), (92, v * 1.35)])
        out.append(f'<path d="M {a[0]:.1f},{a[1]:.1f} L {b[0]:.1f},{b[1]:.1f}" stroke="#D99A14" stroke-width="4" stroke-linecap="round" opacity=".8"/>')
    band = rot(x1, y1, ang, [(-4, -21), (16, -23), (16, 23), (-4, 21)])
    out.append(f'<polygon points="{poly(band)}" fill="#E8553E" stroke="#B43A28" stroke-width="5" stroke-linejoin="round"/>')
    return "\n".join(out)


def magnifier(cx, cy, r=34):
    return (f'<path d="M {cx+r*0.7:.1f},{cy+r*0.7:.1f} L {cx+r*1.6:.1f},{cy+r*1.6:.1f}" stroke="#5B4636" stroke-width="16" stroke-linecap="round"/>'
            f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{r}" fill="#DFF4FF" fill-opacity=".85" stroke="#4F6BED" stroke-width="11"/>'
            f'<path d="M {cx-r*0.45:.1f},{cy-r*0.2:.1f} A {r*0.5:.1f} {r*0.5:.1f} 0 0 1 {cx-r*0.05:.1f},{cy-r*0.5:.1f}" fill="none" stroke="#fff" stroke-width="7" stroke-linecap="round"/>')


def folder(cx, cy, w):
    """작은 폴더 (탭 달린 주황 폴더) — 돋보기 렌즈 안에 크게 보이는 모습"""
    h = w * 0.66
    x0, y0 = cx - w / 2, cy - h / 2 + w * 0.06
    return (f'<rect x="{x0:.1f}" y="{y0 - w*0.13:.1f}" width="{w*0.42:.1f}" height="{w*0.24:.1f}" rx="{w*0.07:.1f}" fill="#E9731B"/>'
            f'<rect x="{x0:.1f}" y="{y0:.1f}" width="{w:.1f}" height="{h:.1f}" rx="{w*0.09:.1f}" fill="#E9731B"/>'
            f'<rect x="{x0:.1f}" y="{y0 + h*0.24:.1f}" width="{w:.1f}" height="{h*0.76:.1f}" rx="{w*0.09:.1f}" fill="#FFA63D"/>'
            f'<rect x="{x0 + w*0.14:.1f}" y="{y0 + h*0.44:.1f}" width="{w*0.34:.1f}" height="{w*0.07:.1f}" rx="{w*0.035:.1f}" fill="#FFF3DF" opacity=".9"/>')


def big_magnifier(lx, ly, r, hx, hy):
    """손에 든 큰 돋보기 — (lx,ly) 렌즈 가운데, (hx,hy) 손잡이 끝(손 자리). 렌즈 안에 폴더"""
    dx, dy = hx - lx, hy - ly
    d = math.hypot(dx, dy)
    ux, uy = dx / d, dy / d
    ex, ey = lx + ux * (r + 4), ly + uy * (r + 4)     # 테 바깥쪽에서 손잡이 시작
    tx, ty = hx + ux * 16, hy + uy * 16               # 손 너머로 조금 더
    out = [f'<path d="M {ex:.1f},{ey:.1f} L {tx:.1f},{ty:.1f}" stroke="#5B4636" stroke-width="24" stroke-linecap="round"/>',
           f'<path d="M {ex:.1f},{ey:.1f} L {tx:.1f},{ty:.1f}" stroke="#8A6A50" stroke-width="10" stroke-linecap="round"/>',
           f'<defs><clipPath id="lens"><circle cx="{lx:.1f}" cy="{ly:.1f}" r="{r - 2:.1f}"/></clipPath></defs>',
           f'<circle cx="{lx:.1f}" cy="{ly:.1f}" r="{r:.1f}" fill="#E6F4FF"/>',
           f'<g clip-path="url(#lens)">' + folder(lx + 2, ly + 4, r * 1.12) +
           f'<path d="M {lx - r:.1f},{ly - r*0.15:.1f} L {lx - r*0.15:.1f},{ly - r:.1f} L {lx + r*0.15:.1f},{ly - r:.1f} L {lx - r:.1f},{ly + r*0.15:.1f} Z" fill="#FFFFFF" opacity=".35"/></g>',
           f'<circle cx="{lx:.1f}" cy="{ly:.1f}" r="{r:.1f}" fill="none" stroke="#4F6BED" stroke-width="14"/>',
           f'<path d="M {lx - r*0.62:.1f},{ly - r*0.28:.1f} A {r*0.68:.1f} {r*0.68:.1f} 0 0 1 {lx - r*0.18:.1f},{ly - r*0.64:.1f}" fill="none" stroke="#fff" stroke-width="8" stroke-linecap="round" opacity=".9"/>']
    return "\n".join(out)


def svg(pose="clean", palette="mint", size=512):
    p = PALETTES[palette]
    parts = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 512 512">',
             f'<defs><linearGradient id="hg" x1="0" y1="0" x2="0.3" y2="1"><stop offset="0" stop-color="{p["head1"]}"/><stop offset="1" stop-color="{p["head2"]}"/></linearGradient></defs>']
    cx, cy = (214, 214) if pose == "clean" else (196, 222) if pose == "explore" else (246, 214)
    fig, (bx, by, brx, bry), P = figure(p, cx, cy)
    parts.append(f'<ellipse cx="{cx + 30}" cy="{by + 66}" rx="150" ry="16" fill="#0B3B30" opacity=".13"/>')
    hx, hy = cx, cy + 34   # 얼굴 위치 (머리 아래쪽 — 아기처럼)
    if pose == "clean":
        parts.append(arm(p, bx - 50, by - 16, bx - 18, by + 10))     # 뒤쪽 팔
        parts.append(fig)
        parts.append(face(hx, hy, mood="clean"))
        parts.append(broom(bx - 112, by - 40, bx + 128, by + 52))
        parts.append(arm(p, bx - 46, by - 6, bx - 28, by - 4))       # 왼손 (손잡이 위쪽)
        parts.append(arm(p, bx + 50, by - 14, bx + 58, by + 22))      # 오른손 (손잡이 아래쪽)
        parts.append('<circle cx="468" cy="430" r="15" fill="#D7E3EE"/><circle cx="448" cy="446" r="11" fill="#E6EEF5"/><circle cx="488" cy="452" r="9" fill="#E6EEF5"/>')
        parts.append(sparkle(428, 312, 26))
        parts.append(sparkle(480, 372, 15))
        parts.append(sparkle(80, 116, 15, p["head1"]))
    elif pose == "happy":
        parts.append(arm(p, bx + 40, by - 10, bx + 126, by - 70))   # 흔드는 손 (몸 뒤에서 나옴)
        parts.append(fig)
        parts.append(arm(p, bx - 54, by - 10, bx - 84, by + 26))
        parts.append(face(hx, hy, mood="happy"))
    elif pose == "cheer":
        parts.append(arm(p, bx - 40, by - 14, bx - 138, by - 70))  # 두 팔 번쩍 (몸 뒤에서 나옴)
        parts.append(arm(p, bx + 40, by - 14, bx + 138, by - 70))
        parts.append(fig)
        parts.append(face(hx, hy, mood="cheer"))
        parts.append(sparkle(70, 150, 26))
        parts.append(sparkle(446, 120, 22))
        parts.append(sparkle(456, 290, 14, p["head1"]))
    elif pose == "sleepy":
        parts.append(fig)
        parts.append(arm(p, bx - 54, by - 8, bx - 66, by + 30))
        parts.append(arm(p, bx + 54, by - 8, bx + 66, by + 30))
        parts.append(face(hx, hy + 4, mood="sleepy"))
        parts.append(f'<text x="398" y="120" font-family="Arial Black, Arial" font-weight="900" font-size="64" fill="{p["line"]}" opacity=".75">Z</text>')
        parts.append(f'<text x="446" y="74" font-family="Arial Black, Arial" font-weight="900" font-size="42" fill="{p["line"]}" opacity=".55">z</text>')
    elif pose == "explore":
        # 깃털 탐색기: 큰 돋보기를 들고 폴더를 들여다봄
        lx, ly, r = 390, 246, 78
        hx, hy = bx + 62, by - 26
        parts.append(fig)
        parts.append(arm(p, bx - 54, by - 8, bx - 72, by + 28))      # 왼팔 (내림)
        parts.append(face(cx, cy + 34, mood="clean"))
        parts.append(big_magnifier(lx, ly, r, hx, hy))
        parts.append(arm(p, bx + 44, by - 4, hx, hy))                # 오른손이 손잡이를 쥠
        parts.append(sparkle(452, 108, 24))
        parts.append(sparkle(490, 170, 13))
        parts.append(sparkle(70, 120, 15, p["head1"]))
    elif pose == "search":
        parts.append(fig)
        parts.append(arm(p, bx - 54, by - 8, bx - 68, by + 30))
        parts.append(face(hx, hy, mood="happy"))
        parts.append(magnifier(bx + 118, by - 52))
        parts.append(arm(p, bx + 52, by - 12, bx + 96, by - 30))
    parts.append("</svg>")
    return "\n".join(parts)


def render(svg_text, png_path, size):
    tmp = png_path + ".svg"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(svg_text)
    subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size), "-o", png_path, tmp], check=True)
    os.remove(tmp)


def build_res(res):
    """앱 리소스: 아이콘(노란 깃털이 + 돋보기)"""
    from PIL import Image
    tmp = os.path.join(res, "_tmp")
    os.makedirs(tmp, exist_ok=True)
    big = os.path.join(tmp, "explore.png")
    render(svg("explore", "yellow"), big, 1024)
    im = Image.open(big).convert("RGBA")
    os.makedirs(os.path.join(res, "icons"), exist_ok=True)
    im.resize((128, 128), Image.LANCZOS).save(os.path.join(res, "icons", "feather-explorer-128.png"))
    im.resize((256, 256), Image.LANCZOS).save(os.path.join(res, "icons", "feather-explorer-256.png"))
    sizes = [(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48), (64, 64), (128, 128), (256, 256)]
    im.save(os.path.join(res, "app.ico"), sizes=sizes)
    with open(os.path.join(res, "icons", "feather-explorer.svg"), "w", encoding="utf-8") as f:
        f.write(svg("explore", "yellow"))
    for f in os.listdir(tmp):
        os.remove(os.path.join(tmp, f))
    os.rmdir(tmp)


if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[1] == "--res":
        build_res(sys.argv[2])
        print("res ok")
        sys.exit(0)

    out = sys.argv[1] if len(sys.argv) > 1 else "/tmp/character"
    os.makedirs(out, exist_ok=True)
    for pose in ("explore", "clean", "happy", "cheer", "sleepy", "search"):
        pal = "yellow" if pose == "explore" else "mint"
        render(svg(pose, pal), os.path.join(out, pose + ".png"), 512)
        with open(os.path.join(out, pose + ".svg"), "w", encoding="utf-8") as f:
            f.write(svg(pose, pal))
    print("ok", out)
