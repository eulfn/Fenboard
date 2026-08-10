import{t as e}from"./CodeBlock-CiZVQjp7.js";import{t}from"./index-DFRDuY9A.js";import{t as n}from"./Reveal-Dg9opMso.js";var r=t(),i=[{cmd:`inputvis`,desc:`Start the overlay directly`},{cmd:`fenboard gui`,desc:`Open the GTK4 configurator`},{cmd:`fenboard toggle`,desc:`Toggle overlay on/off`},{cmd:`fenboard stop`,desc:`Stop the overlay`},{cmd:`fenboard status`,desc:`Check if overlay is running`},{cmd:`fenboard swap`,desc:`Swap keyboard and mouse positions`},{cmd:`fenboard set color-active ff0000ff`,desc:`Set active key color (RRGGBBAA)`},{cmd:`fenboard reload`,desc:`Reload config from disk`}],a=`# Appearance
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
key = SPACE,65,102,142,100,45`;function o(){return(0,r.jsxs)(`div`,{className:`max-w-4xl mx-auto px-5 py-20`,children:[(0,r.jsx)(n,{children:(0,r.jsx)(`h1`,{className:`text-3xl md:text-4xl font-bold tracking-tight mb-4`,children:`Usage`})}),(0,r.jsx)(n,{delay:.05,children:(0,r.jsx)(`p`,{className:`text-zinc-400 mb-12 max-w-[55ch]`,children:`CLI commands, configuration, and autostart setup.`})}),(0,r.jsxs)(n,{delay:.08,children:[(0,r.jsx)(`h2`,{className:`text-xl font-semibold mb-5`,children:`Commands`}),(0,r.jsx)(`div`,{className:`rounded-xl border border-zinc-800 overflow-hidden mb-12`,children:i.map((e,t)=>(0,r.jsxs)(`div`,{className:`flex flex-col sm:flex-row sm:items-center gap-1 sm:gap-6 px-5 py-3 ${t<i.length-1?`border-b border-zinc-800/40`:``}`,children:[(0,r.jsx)(`code`,{className:`font-mono text-sm text-accent shrink-0`,children:e.cmd}),(0,r.jsx)(`span`,{className:`text-sm text-zinc-400`,children:e.desc})]},e.cmd))})]}),(0,r.jsxs)(n,{delay:.1,children:[(0,r.jsx)(`h2`,{className:`text-xl font-semibold mb-4`,children:`Autostart (Hyprland)`}),(0,r.jsx)(e,{title:`hyprland.conf`,code:`exec-once = inputvis`,className:`mb-12`})]}),(0,r.jsxs)(n,{delay:.12,children:[(0,r.jsx)(`h2`,{className:`text-xl font-semibold mb-2`,children:`Configuration`}),(0,r.jsx)(`p`,{className:`text-sm text-zinc-500 mb-4 font-mono`,children:`~/.config/inputvis/config.ini`}),(0,r.jsx)(e,{title:`config.ini`,code:a})]})]})}export{o as default};