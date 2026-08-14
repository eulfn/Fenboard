import{t as e}from"./CodeBlock-DAr4VwRz.js";import{t}from"./index-C3Uxz9fe.js";import{t as n}from"./Reveal-BD28TfBg.js";var r=t();function i(){return(0,r.jsx)(`section`,{className:`py-20`,children:(0,r.jsxs)(`div`,{className:`max-w-3xl mx-auto px-5`,children:[(0,r.jsx)(n,{children:(0,r.jsx)(`span`,{className:`inline-block font-mono text-sm text-accent mb-4`,children:`Usage`})}),(0,r.jsx)(n,{delay:.04,children:(0,r.jsx)(`h1`,{className:`text-3xl md:text-4xl lg:text-5xl font-bold tracking-tight mb-4`,children:`Using Fenboard`})}),(0,r.jsxs)(n,{delay:.08,children:[(0,r.jsx)(`h2`,{className:`text-xl font-semibold mb-3`,children:`CLI`}),(0,r.jsx)(e,{code:`inputvis              # Start the overlay directly
fenboard gui          # Open the GTK4 configurator
fenboard toggle       # Toggle overlay on/off
fenboard stop         # Stop the overlay
fenboard status       # Check if overlay is running
fenboard swap         # Swap keyboard <-> mouse positions
fenboard set color-active ff0000ff   # Set active color (RRGGBBAA)
fenboard reload       # Reload config from disk`})]}),(0,r.jsxs)(n,{delay:.1,children:[(0,r.jsx)(`h2`,{className:`text-xl font-semibold mt-10 mb-3`,children:`Autostart (Hyprland)`}),(0,r.jsx)(e,{code:`exec-once = inputvis`})]}),(0,r.jsxs)(n,{delay:.12,children:[(0,r.jsx)(`h2`,{className:`text-xl font-semibold mt-10 mb-3`,children:`Configuration`}),(0,r.jsxs)(`p`,{className:`text-zinc-400 mb-4`,children:[`Config file: `,(0,r.jsx)(`code`,{className:`text-accent`,children:`~/.config/inputvis/config.ini`})]}),(0,r.jsx)(e,{code:`# Appearance
font = Inter
font_size = 16
scale = 1.3

# Colors (RRGGBBAA hex)
color_active = fde047dd
color_outline = 99999999
color_text = ffffffff

# Position
anchor = bottom-left
margin_bottom = 220
margin_left = 18

# Components
keyboard = on
mouse = on

# Key definitions: label,scancode,x,y,w,h
key = W,25,76,10,60,60
key = A,38,10,76,60,60
key = S,39,76,76,60,60
key = D,40,142,76,60,60
key = SHIFT,50,10,142,86,45
key = SPACE,65,102,142,100,45`})]}),(0,r.jsxs)(n,{delay:.14,children:[(0,r.jsx)(`h2`,{className:`text-xl font-semibold mt-10 mb-3`,children:`Architecture`}),(0,r.jsx)(e,{code:`inputvis.c          -> C overlay binary (Wayland + Cairo + libinput)
src/fenboard.c      -> CLI entry point
src/gui.c           -> GTK4/Libadwaita configurator
src/config_parser.c -> Shared INI config reader/writer`}),(0,r.jsx)(`p`,{className:`text-zinc-400 text-sm mt-3`,children:`Licensed under MIT.`})]})]})})}export{i as default};