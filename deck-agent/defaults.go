package main

import "runtime"

func act(t string) *Action { return &Action{Type: t} }

func defaultConfig() Config {
	c := defaultConfigBase()
	if runtime.GOOS == "linux" {
		linuxDefaults(&c)
	}
	return c
}

// linuxDefaults passt die Startseiten an Linux an (Programme statt Windows-Links).
func linuxDefaults(c *Config) {
	for pi := range c.Pages {
		for wi := range c.Pages[pi].Widgets {
			w := &c.Pages[pi].Widgets[wi]
			switch w.ID {
			case "p_discord":
				w.Tap = &Action{Type: "launch", Target: "discord"}
			case "p_spotify":
				w.Tap = &Action{Type: "launch", Target: "spotify"}
			case "p_downloads":
				w.Tap = &Action{Type: "launch", Target: "~/Downloads"}
			case "p_lock":
				w.Sub = "Bildschirm"
			case "s_mute":
				w.Sub = "System"
			case "p_clip", "g_clip":
				w.Sub = "Taste anpassen"
			}
		}
	}
	// Seite für das Headset über novapro (github.com/FuFuEZ/nova-pro-linux)
	b := func(id, label, sub, icon string, x, y int, a *Action) Widget {
		return Widget{ID: id, Kind: "btn", X: x, Y: y, W: 1, H: 1, Label: label, Sub: sub, Icon: icon, Bind: Bind{Src: "none"}, Tap: a}
	}
	run := func(cmd string) *Action { return &Action{Type: "run", Target: cmd} }
	c.Pages = append(c.Pages, Page{ID: "headset", Title: "Headset", Sub: "Nova Pro", Cols: 4, Rows: 3, Widgets: []Widget{
		b("h_anc", "ANC", "an", "headphones", 0, 0, run("novapro set anc anc")),
		b("h_trans", "Transparenz", "an", "user", 1, 0, run("novapro set anc transparenz")),
		b("h_ancoff", "ANC", "aus", "xmark", 2, 0, run("novapro set anc aus")),
		b("h_mic", "Mikro", "stumm schalten", "mic", 3, 0, &Action{Type: "sonar", Cmd: "mute-toggle", Ch: "chatCapture"}),
		b("h_eqflat", "EQ Flat", "", "music", 0, 1, run("novapro set eq-kurve Flat")),
		b("h_eqbass", "EQ Bass", "", "music", 1, 1, run("novapro set eq-kurve 'Bass Boost'")),
		b("h_eqshoot", "EQ Shooter", "Schritte", "gamepad", 2, 1, run("novapro set eq-kurve 'Schritte (Shooter)'")),
		b("h_eqvoice", "EQ Stimme", "Focus", "chat", 3, 1, run("novapro set eq-kurve 'Focus / Stimme'")),
		b("h_sideoff", "Sidetone", "aus", "volume", 0, 2, run("novapro set sidetone aus")),
		b("h_sidemid", "Sidetone", "mittel", "volume", 1, 2, run("novapro set sidetone mittel")),
		b("h_app", "novapro", "öffnen", "gear", 2, 2, &Action{Type: "launch", Target: "novapro-gui"}),
		b("h_audio", "Audio", "Seite", "volume", 3, 2, &Action{Type: "page", Page: "audio"}),
	}})
}

func defaultConfigBase() Config {
	vs := func(id, label, ch, icon string, x int) Widget {
		return Widget{ID: id, Kind: "vs", X: x, Y: 0, W: 1, H: 3, Label: label, Icon: icon,
			Bind: Bind{Src: "sonar.volume", Ch: ch}, Long: &Action{Type: "sonar", Cmd: "mute-toggle", Ch: ch}}
	}
	btn := func(id, label, sub, icon string, x, y int, a *Action) Widget {
		return Widget{ID: id, Kind: "btn", X: x, Y: y, W: 1, H: 1, Label: label, Sub: sub, Icon: icon, Bind: Bind{Src: "none"}, Tap: a}
	}
	val := func(id, label, src, icon string, x int) Widget {
		return Widget{ID: id, Kind: "val", X: x, Y: 0, W: 1, H: 2, Label: label, Icon: icon, Bind: Bind{Src: src}}
	}
	return Config{
		Display:    DisplayCfg{Host: "192.168.178.52", Port: 7777},
		EditorPort: 8099,
		Autostart:  true,
		Pages: []Page{
			{ID: "audio", Title: "Audio", Sub: "Sonar", Cols: 6, Rows: 4, Widgets: []Widget{
				vs("a_master", "Master", "master", "volume", 0),
				vs("a_game", "Game", "game", "gamepad", 1),
				vs("a_chat", "Chat", "chatRender", "chat", 2),
				vs("a_media", "Media", "media", "music", 3),
				vs("a_aux", "Aux", "aux", "plus", 4),
				vs("a_mic", "Mikro", "chatCapture", "mic", 5),
				{ID: "a_chatmix", Kind: "hs", X: 0, Y: 3, W: 6, H: 1, Label: "ChatMix", Sub: "Spiel ↔ Chat", Bind: Bind{Src: "sonar.chatmix"}},
			}},
			{ID: "apps", Title: "Starten", Sub: "Apps · Spiele", Cols: 4, Rows: 3, Widgets: []Widget{
				btn("p_discord", "Discord", "öffnen", "chat", 0, 0, &Action{Type: "url", Target: "discord://"}),
				btn("p_steam", "Steam", "öffnen", "gamepad", 1, 0, &Action{Type: "url", Target: "steam://open/main"}),
				btn("p_spotify", "Spotify", "öffnen", "music", 2, 0, &Action{Type: "url", Target: "spotify:"}),
				btn("p_browser", "Browser", "öffnen", "globe", 3, 0, &Action{Type: "url", Target: "https://ha.tamaragha.de"}),
				btn("p_cs2", "CS2", "starten", "gamepad", 0, 1, &Action{Type: "url", Target: "steam://rungameid/730"}),
				btn("p_downloads", "Downloads", "Ordner", "folder", 1, 1, &Action{Type: "launch", Target: "%USERPROFILE%\\Downloads"}),
				btn("p_mute", "Mikro", "stumm schalten", "mic", 2, 1, &Action{Type: "sonar", Cmd: "mute-toggle", Ch: "chatCapture"}),
				btn("p_clip", "Clip", "Alt+F10", "record", 3, 1, &Action{Type: "keys", Keys: "alt+f10"}),
				btn("p_audio", "Audio", "Seite", "volume", 0, 2, &Action{Type: "page", Page: "audio"}),
				btn("p_feierabend", "Feierabend", "Makro", "bolt", 1, 2, &Action{Type: "seq", Steps: []Action{
					{Type: "sonar", Cmd: "mute-on", Ch: "master"}, {Type: "wait", Ms: 300}, {Type: "system", Cmd: "lock"}}}),
				btn("p_lock", "Sperren", "Win+L", "lock", 2, 2, &Action{Type: "system", Cmd: "lock"}),
				btn("p_system", "System", "Seite", "monitor", 3, 2, &Action{Type: "page", Page: "system"}),
			}},
			{ID: "system", Title: "System", Sub: "", Cols: 4, Rows: 4, Widgets: []Widget{
				val("s_cpu", "CPU", "stat.cpu", "microchip", 0),
				val("s_gpu", "GPU", "stat.gpu", "gpu", 1),
				val("s_ram", "RAM", "stat.ram", "memory", 2),
				val("s_temp", "GPU-Temp.", "stat.gputemp", "temp", 3),
				btn("s_prev", "Zurück", "", "prev", 0, 2, &Action{Type: "media", Cmd: "prev"}),
				btn("s_play", "Play/Pause", "", "play", 1, 2, &Action{Type: "media", Cmd: "playpause"}),
				btn("s_next", "Weiter", "", "next", 2, 2, &Action{Type: "media", Cmd: "next"}),
				btn("s_mute", "Stumm", "Windows", "volume", 3, 2, &Action{Type: "media", Cmd: "mute"}),
				btn("s_lock", "Sperren", "", "lock", 0, 3, &Action{Type: "system", Cmd: "lock"}),
				btn("s_monitor", "Monitor", "aus", "monitor", 1, 3, &Action{Type: "system", Cmd: "monitoroff"}),
				btn("s_sleep", "Schlafen", "", "moon", 2, 3, &Action{Type: "system", Cmd: "sleep"}),
				{ID: "s_off", Kind: "btn", X: 3, Y: 3, W: 1, H: 1, Label: "Aus", Sub: "lange drücken", Icon: "power", Color: "#f87171",
					Bind: Bind{Src: "none"}, Long: &Action{Type: "system", Cmd: "shutdown"}},
			}},
			{ID: "gaming", Title: "Spielen", Sub: "automatisch", Cols: 4, Rows: 4, Hidden: true, Widgets: []Widget{
				{ID: "g_game", Kind: "vs", X: 0, Y: 0, W: 1, H: 3, Label: "Game", Icon: "gamepad", Bind: Bind{Src: "sonar.volume", Ch: "game"},
					Long: &Action{Type: "sonar", Cmd: "mute-toggle", Ch: "game"}},
				{ID: "g_chat", Kind: "vs", X: 1, Y: 0, W: 1, H: 3, Label: "Chat", Icon: "chat", Bind: Bind{Src: "sonar.volume", Ch: "chatRender"},
					Long: &Action{Type: "sonar", Cmd: "mute-toggle", Ch: "chatRender"}},
				{ID: "g_mic", Kind: "tog", X: 2, Y: 0, W: 2, H: 1, Label: "Mikro", Icon: "mic", Bind: Bind{Src: "sonar.mute", Ch: "chatCapture"},
					Tap: &Action{Type: "sonar", Cmd: "mute-toggle", Ch: "chatCapture"}},
				btn("g_deaf", "Discord", "taub", "headphones", 2, 1, &Action{Type: "keys", Keys: "ctrl+shift+d"}),
				btn("g_clip", "Clip", "Alt+F10", "record", 3, 1, &Action{Type: "keys", Keys: "alt+f10"}),
				btn("g_play", "Musik", "Play/Pause", "play", 2, 2, &Action{Type: "media", Cmd: "playpause"}),
				btn("g_audio", "Alle", "Seiten", "volume", 3, 2, &Action{Type: "page", Page: "audio"}),
				{ID: "g_chatmix", Kind: "hs", X: 0, Y: 3, W: 4, H: 1, Label: "ChatMix", Bind: Bind{Src: "sonar.chatmix"}},
			}},
		},
		Rules: []Rule{
			{Process: "cs2.exe", Page: "gaming", Open: true},
		},
	}
}
