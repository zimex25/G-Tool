# Renders the UI icon strips (white glyphs on transparent) from Microsoft's
# Fluent System Icons font (MIT licence). Order here = index in the code.
# (The last slots of the strips are drawn by hand: the tyre (two circles and the
# tread's blocks), then road, music, sound and shader (0.9.7.1). Add them again
# after running this.)
import json, sys
from PIL import Image, ImageDraw, ImageFont
font_dir = sys.argv[1]; out_dir = sys.argv[2]
NAMES = ['home','folder_open','games','cube','image','arrow_export','settings','info',
         'search','filter','arrow_reset','paint_brush','color','cube_tree','folder',
         'document_text','layer','weather_moon','history','navigation','box_multiple',
         'eye','save','question_circle','open','zoom_fit','vehicle_car','image_multiple',
         'cube_multiple','arrow_sync','apps','checkmark','video_clip','grid','text_bullet_list_ltr','paint_bucket','zoom_in','color_background','stop']
for style in ('regular',):
    cmap = json.load(open(f'{font_dir}/FluentSystemIcons-Regular.json'))
    for cell in (20, 32):
        f = ImageFont.truetype(f'{font_dir}/FluentSystemIcons-Regular.ttf', cell)
        img = Image.new('RGBA', (cell * len(NAMES), cell), (255, 255, 255, 0))
        d = ImageDraw.Draw(img)
        for i, n in enumerate(NAMES):
            cp = cmap[f'ic_fluent_{n}_24_regular']
            ch = chr(cp)
            bb = d.textbbox((0, 0), ch, font=f)
            w, h = bb[2] - bb[0], bb[3] - bb[1]
            x = i * cell + (cell - w) // 2 - bb[0]
            y = (cell - h) // 2 - bb[1]
            d.text((x, y), ch, font=f, fill=(255, 255, 255, 255))
        img.save(f'{out_dir}/ui_icons_{cell}.png', optimize=True)
        print(cell, img.size)
