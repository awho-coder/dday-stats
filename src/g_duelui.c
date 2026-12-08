/*
 * g_duelui.c -- interfaz del jugador en duelo o torneo con ready (duel_ui 1, apagada por defecto).
 *
 *   Sala     el menu del duelo: los dos equipos arriba y todas las acciones abajo (entrar, clase,
 *            listo, mapa, pausa...). Reemplaza al menu principal y al de equipos (teclas B y N);
 *            ademas se abre sola al aparecer en un equipo.
 *   Franja   arriba al centro (programa de la barra de estado, igual para todos): calentamiento
 *            y quien falta, o en pausa; con la partida en juego no hay nada. Reemplaza el texto del
 *            centro cada 10 s. Que es un duelo o un torneo se ve en el TAB.
 *   Pausa    panel con quien la pidio, cuanto queda y quien falta por seguir.
 *
 * Los paneles son un PMenu con dibujo propio (DuelUI_Draw): se manejan con [ ] y Enter como
 * los demas menus. La fila 0 del menu lleva una marca para reconocerlos.
 */

#include "g_local.h"
#include <stdarg.h>

void client_menu (edict_t *ent, int entry, char *text, int align, void *arg,
				  void (*SelectFunc)(edict_t *ent, struct pmenu_s *entry, int choice));
void M_ChooseMOS (edict_t *ent);
void MainMenu (edict_t *ent);
void M_Team_Join (edict_t *ent, pmenu_t *p, int choice);
void M_Observe_Choose (edict_t *ent, pmenu_t *p, int choice);
void PMenu_Open (edict_t *ent, pmenu_t *entries, int cur, int num);

extern int		countdownActive;

#define DU_PANEL_Y		-46		// pics/ffa_score.png (320 x 332), como el TAB
#define DU_X			32
#define DU_BOTTOM		214		// ultima fila de acciones

enum { DU_NONE, DU_WAITING, DU_COUNT, DU_PLAY, DU_PAUSE };

static cvar_t	*duel_ui;
static char		du_marker;		// su direccion marca los menus de esta interfaz

static struct
{
	int			state;			// estado con el que se abrio el panel
	int			auto_team;		// equipo (+1) al que ya se le abrio la sala sola
	int			auto_pause;		// numero de la ultima pausa que ya se le abrio sola
	unsigned	hash;			// del ultimo panel mandado
	char		map_row[32];	// "Aceptar <mapa>"
	char		join_row[2][32];	// "Entrar a <equipo>"
	int			target;			// companero elegido en "Mi equipo" (numero de cliente + 1)
	char		target_name[16];
	char		team_row[12][32];
} du[MAX_CLIENTS];

static char		du_strip[256];
static qboolean	du_classic;		// "Mas opciones": abrir el menu principal de siempre

void DuelUI_Init (void)
{
	duel_ui = gi.cvar ("duel_ui", "0", 0);
}

void DuelUI_Reset (void)
{
	memset (du, 0, sizeof(du));
	du_strip[0] = '\0';
}

qboolean DuelUI_Active (void)
{
	return duel_ui && duel_ui->value && Ready_ModeOn ();
}

void DuelUI_ClientDisconnect (edict_t *ent)
{
	int n = ent - g_edicts - 1;

	if (n >= 0 && n < MAX_CLIENTS)
		memset (&du[n], 0, sizeof(du[n]));
}

qboolean DuelUI_PanelOpen (edict_t *ent)
{
	return ent->client && ent->client->menu && ent->client->menu->entries[0].arg == &du_marker;
}

static int DuelUI_State (void)
{
	if (!DuelUI_Active () || level.intermissiontime)
		return DU_NONE;
	if (Ready_Paused ())
		return DU_PAUSE;
	if (Ready_Waiting ())
		return DU_WAITING;
	if (countdownActive)
		return DU_COUNT;
	return Ready_Started () ? DU_PLAY : DU_NONE;
}

/*
=================
Acciones
=================
*/

static void M_Du_Close (edict_t *ent, pmenu_t *p, int choice)	{ PMenu_Close (ent); }
static void M_Du_Ready (edict_t *ent, pmenu_t *p, int choice)	{ Cmd_Ready_f (ent); }
static void M_Du_Captain (edict_t *ent, pmenu_t *p, int choice)	{ Ready_ClaimCaptain (ent); }
static void M_Du_NotReady (edict_t *ent, pmenu_t *p, int choice)	{ Cmd_NotReady_f (ent); }
static void M_Du_Pause (edict_t *ent, pmenu_t *p, int choice)	{ PMenu_Close (ent); Cmd_Pause_f (ent); }
static void M_Du_Resume (edict_t *ent, pmenu_t *p, int choice)	{ Cmd_Resume_f (ent); }
static void M_Du_Cancel (edict_t *ent, pmenu_t *p, int choice)	{ Cmd_Cancel_f (ent); }
static void M_Du_Class (edict_t *ent, pmenu_t *p, int choice)	{ PMenu_Close (ent); M_ChooseMOS (ent); }
static void M_Du_Join0 (edict_t *ent, pmenu_t *p, int choice)	{ PMenu_Close (ent); M_Team_Join (ent, NULL, 11); }
static void M_Du_Join1 (edict_t *ent, pmenu_t *p, int choice)	{ PMenu_Close (ent); M_Team_Join (ent, NULL, 12); }

static void M_Du_Back (edict_t *ent, pmenu_t *p, int choice)	{ PMenu_Close (ent); DuelUI_Open (ent); }
static void M_Du_MyTeam (edict_t *ent, pmenu_t *p, int choice);

// el companero elegido, si ent sigue siendo capitan y el otro sigue en su equipo
static edict_t *DuelUI_Mate (edict_t *ent)
{
	int		n = ent - g_edicts - 1, team = Ready_TeamOfPlayer (ent);
	edict_t	*t;

	if (team < 0 || Ready_CaptainOf (team) != ent || du[n].target < 1 || du[n].target > game.maxclients)
		return NULL;
	t = g_edicts + du[n].target;
	if (!t->inuse || !t->client || t == ent || Ready_TeamOfPlayer (t) != team ||
		strcmp (t->client->pers.netname, du[n].target_name))
		return NULL;
	return t;
}

static void M_Du_GiveCaptain (edict_t *ent, pmenu_t *p, int choice)
{
	edict_t *t = DuelUI_Mate (ent);

	PMenu_Close (ent);
	if (t)
		Ready_PassCaptain (ent, t);
	DuelUI_Open (ent);
}

static void M_Du_Bench (edict_t *ent, pmenu_t *p, int choice)
{
	edict_t *t = DuelUI_Mate (ent);

	PMenu_Close (ent);
	if (t)
	{
		safe_bprintf (PRINT_HIGH, "El capitan %s saco a %s del equipo.\n", ent->client->pers.netname,
			t->client->pers.netname);
		Player_ToSpectator (t);
	}
	M_Du_MyTeam (ent, NULL, 0);
}

static void M_Du_PickMate (edict_t *ent, pmenu_t *p, int choice)
{
	int n = ent - g_edicts - 1, slot = (int)(size_t)p->arg;

	PMenu_Close (ent);
	if (slot < 1 || slot > game.maxclients || !g_edicts[slot].inuse || !g_edicts[slot].client)
		return;
	du[n].target = slot;
	Com_sprintf (du[n].target_name, sizeof(du[n].target_name), "%s", g_edicts[slot].client->pers.netname);

	memset (ent->client->menu_cur, 0, sizeof(ent->client->menu_cur));
	client_menu (ent, 4, du[n].target_name, PMENU_ALIGN_CENTER, NULL, NULL);
	client_menu (ent, 7, "Hacerlo capitan", PMENU_ALIGN_CENTER, NULL, M_Du_GiveCaptain);
	client_menu (ent, 8, "Mandar a espectador", PMENU_ALIGN_CENTER, NULL, M_Du_Bench);
	client_menu (ent, 10, "Volver", PMENU_ALIGN_CENTER, NULL, M_Du_MyTeam);
	client_menu (ent, 12, "*[ y ] mover, Enter elegir", PMENU_ALIGN_CENTER, NULL, NULL);
	PMenu_Open (ent, ent->client->menu_cur, 7, MENU_MAX);
}

static void M_Du_MyTeam (edict_t *ent, pmenu_t *p, int choice)
{
	int		n = ent - g_edicts - 1, i, count = 0, row = 7, team = Ready_TeamOfPlayer (ent);
	edict_t	*e;

	PMenu_Close (ent);
	if (team < 0 || Ready_CaptainOf (team) != ent)
		return;

	memset (ent->client->menu_cur, 0, sizeof(ent->client->menu_cur));
	client_menu (ent, 4, "*Mi equipo", PMENU_ALIGN_CENTER, NULL, NULL);
	client_menu (ent, 5, "elige a un companero", PMENU_ALIGN_CENTER, NULL, NULL);
	for (i = 1; i <= game.maxclients && count < 12; i++)
	{
		e = g_edicts + i;
		if (e == ent || !e->inuse || !e->client || Ready_TeamOfPlayer (e) != team)
			continue;
		Com_sprintf (du[n].team_row[count], sizeof(du[n].team_row[count]), "%.15s", e->client->pers.netname);
		client_menu (ent, row++, du[n].team_row[count], PMENU_ALIGN_CENTER, (void *)(size_t)i, M_Du_PickMate);
		count++;
	}
	if (!count)
		client_menu (ent, row++, "(no hay companeros)", PMENU_ALIGN_CENTER, NULL, NULL);
	row++;
	client_menu (ent, row, "Volver", PMENU_ALIGN_CENTER, NULL, M_Du_Back);
	client_menu (ent, row + 2, "*[ y ] mover, Enter elegir", PMENU_ALIGN_CENTER, NULL, NULL);
	PMenu_Open (ent, ent->client->menu_cur, count ? 7 : row, MENU_MAX);
}

static void M_Du_More (edict_t *ent, pmenu_t *p, int choice)
{
	du_classic = true;
	MainMenu (ent);
	du_classic = false;
}
static void M_Du_Maps (edict_t *ent, pmenu_t *p, int choice)	{ Torneo_OpenMapMenu (ent); }
static void M_Du_Accept (edict_t *ent, pmenu_t *p, int choice)	{ Torneo_AcceptMap (ent); }
static void M_Du_Ref (edict_t *ent, pmenu_t *p, int choice)		{ Torneo_OpenRefMenu (ent); }

// las filas del menu segun el momento y quien mira
static void DuelUI_Rows (edict_t *ent, int state)
{
	int			n = ent - g_edicts - 1, row = 1, team = Ready_TeamOfPlayer (ent), t;
	edict_t		*cap = team >= 0 ? Ready_CaptainOf (team) : NULL;
	qboolean	act = team >= 0 && (!cap || cap == ent);		// puede actuar como capitan
	// muerto o esperando aparecer con equipo: no se puede cambiar de lado (como el menu de equipos)
	qboolean	busy = ent->client->resp.team_on && (ent->client->limbo_mode || ent->deadflag);
	const char	*map;

	memset (ent->client->menu_cur, 0, sizeof(ent->client->menu_cur));
	ent->client->menu_cur[0].arg = &du_marker;

	if (act && state == DU_WAITING)
	{
		if (!cap)
			client_menu (ent, row++, "Soy capitan", 0, NULL, M_Du_Captain);
		if (Ready_IsReady (team))
			client_menu (ent, row++, "No estamos listos", 0, NULL, M_Du_NotReady);
		else
			client_menu (ent, row++, "Estamos LISTOS", 0, NULL, M_Du_Ready);
		if ((map = Torneo_PendingMap (team)) != NULL)
		{
			Com_sprintf (du[n].map_row, sizeof(du[n].map_row), "Aceptar mapa %.14s", map);
			client_menu (ent, row++, du[n].map_row, 0, NULL, M_Du_Accept);
		}
		client_menu (ent, row++, "Cambiar mapa", 0, NULL, M_Du_Maps);
	}
	if (act && state == DU_PAUSE && !Ready_WantsResume (team))
		client_menu (ent, row++, "Seguir", 0, NULL, M_Du_Resume);
	if (act && state == DU_PLAY)
		client_menu (ent, row++, "Pedir pausa", 0, NULL, M_Du_Pause);
	if (act && (state == DU_PLAY || state == DU_PAUSE || state == DU_COUNT))
		client_menu (ent, row++, "Cancelar partida", 0, NULL, M_Du_Cancel);

	if (team >= 0 && cap == ent)
		client_menu (ent, row++, "Mi equipo", 0, NULL, M_Du_MyTeam);

	if (ent->flyingnun)
		client_menu (ent, row++, "Dejar de observar", 0, NULL, M_Observe_Choose);
	else if (state != DU_PAUSE)
	{
		if (team >= 0)
			client_menu (ent, row++, "Elegir clase", 0, NULL, M_Du_Class);
		for (t = 0; t < 2; t++)
		{
			if (t == team || busy || Ready_TeamsLocked () || (team >= 0 && state != DU_WAITING))
				continue;
			Com_sprintf (du[n].join_row[t], sizeof(du[n].join_row[t]), "%s %.14s",
				team >= 0 ? "Cambiar a" : "Entrar a", team_list[t]->teamname);
			client_menu (ent, row++, du[n].join_row[t], 0, NULL, t ? M_Du_Join1 : M_Du_Join0);
		}
		if (team < 0)
			client_menu (ent, row++, "Observar", 0, NULL, M_Observe_Choose);
	}

	if (Torneo_IsReferee (ent))
		client_menu (ent, row++, "Arbitro", 0, NULL, M_Du_Ref);
	client_menu (ent, row++, "Mas opciones", 0, NULL, M_Du_More);
	client_menu (ent, row, "Cerrar", 0, NULL, M_Du_Close);
}

/*
=================
Dibujo
=================
*/

// una linea de texto del panel; las comillas romperian el layout
static void DuelUI_Line (char *out, int size, int x, int y, qboolean alt, const char *fmt, ...)
{
	char	text[64], *c;
	int		len = strlen (out);
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (text, sizeof(text), fmt, ap);
	va_end (ap);
	text[34] = '\0';
	for (c = text; *c; c++)
		if (*c == '"')
			*c = '\'';
	if (len + (int)strlen (text) + 40 < size)
		Com_sprintf (out + len, size - len, "xv %i yv %i %s \"%s\" ", x, y, alt ? "string2" : "string", text);
}

static void DuelUI_Center (char *out, int size, int y, qboolean alt, const char *text)
{
	int len = strlen (text);

	if (len > 32)
		len = 32;
	DuelUI_Line (out, size, 160 - len * 4, y, alt, "%.32s", text);
}

static int DuelUI_Team (char *out, int size, edict_t *viewer, int t, int y, int max)
{
	int		i, shown = 0, total = 0, other = 0;
	edict_t	*e, *cap = Ready_CaptainOf (t);

	for (i = 1; i <= game.maxclients; i++)
	{
		e = g_edicts + i;
		if (!e->inuse || !e->client || !e->client->resp.team_on)
			continue;
		if (e->client->resp.team_on == team_list[t])
			total++;
		else if (e->client->resp.team_on == team_list[!t])
			other++;
	}

	DuelUI_Line (out, size, DU_X, y, true, "%-18.18s %13s", team_list[t]->teamname,
		Ready_IsReady (t) ? "LISTO" : !total ? "SIN JUGADORES" : !cap ? "SIN CAPITAN" : "FALTA");
	y += 11;

	for (i = 1; i <= game.maxclients && shown < max; i++)
	{
		e = g_edicts + i;
		if (!e->inuse || !e->client || e->client->resp.team_on != team_list[t])
			continue;
		DuelUI_Line (out, size, DU_X, y, e == viewer, "%c %-20.20s %s", e == cap ? '*' : ' ',
			e->client->pers.netname, e == cap ? "capitan" : e->ai ? "bot" : "");
		y += 9;
		shown++;
	}
	if (total > shown)
	{
		DuelUI_Line (out, size, DU_X, y, false, "  y %d mas", total - shown);
		y += 9;
	}
	else if (other > total)
	{
		DuelUI_Line (out, size, DU_X, y, false, other - total == 1 ? "  (falta %d para ir parejos)" : "  (faltan %d para ir parejos)",
			other - total);
		y += 9;
	}
	return y;
}

// bottom: donde empiezan las acciones; los nombres usan lo que queda
static void DuelUI_Sala (char *out, int size, edict_t *ent, int bottom)
{
	int			y, max = (bottom - 68) / 18, team = Ready_TeamOfPlayer (ent), minutes = (int)gi.cvar ("ready_time", "0", 0)->value;
	edict_t		*cap = team >= 0 ? Ready_CaptainOf (team) : NULL;
	char		line[48];
	const char	*name = Torneo_Name ();

	DuelUI_Center (out, size, -12, true, name[0] ? name : "SALA DEL DUELO");
	if (minutes > 0)
		Com_sprintf (line, sizeof(line), "%.12s  %d min%s", level.mapname, minutes, name[0] ? "  OFICIAL" : "");
	else
		Com_sprintf (line, sizeof(line), "%.12s  sin tiempo%s", level.mapname, name[0] ? "  OFICIAL" : "");
	DuelUI_Center (out, size, 0, false, line);
	if (Ready_TeamsLocked ())
		DuelUI_Center (out, size, 9, true, "equipos bloqueados");

	if (max < 2)
		max = 2;
	y = DuelUI_Team (out, size, ent, 0, 18, max);
	y = DuelUI_Team (out, size, ent, 1, y + 6, max);

	if (team >= 0 && cap && cap != ent && y + 14 <= bottom)
		DuelUI_Center (out, size, y + 6, false, "El listo lo pone tu capitan");
}

static void DuelUI_Pausa (char *out, int size, edict_t *ent)
{
	int			t, y, team, left, resume;
	const char	*who;
	char		line[48];

	Ready_PauseState (&team, &who, &left, &resume);

	DuelUI_Center (out, size, -12, true, "PARTIDA EN PAUSA");
	if (team >= 0)
		Com_sprintf (line, sizeof(line), "La pidio %.10s (%.12s)", team_list[team]->teamname, who);
	else if (team == -1)
		Com_sprintf (line, sizeof(line), "Se desconecto %.16s", who);
	else
		Com_sprintf (line, sizeof(line), "La puso el arbitro %.12s", who);
	DuelUI_Center (out, size, 14, false, line);

	if (resume > 0)
		Com_sprintf (line, sizeof(line), "SIGUE EN %d", resume);
	else if (team >= 0)
		Com_sprintf (line, sizeof(line), "Sigue sola en %d:%02d", left / 60, left % 60);
	else if (team == -1)
		Com_sprintf (line, sizeof(line), "Sigue cuando vuelva");
	else
		Com_sprintf (line, sizeof(line), "Sigue cuando el la saque");
	DuelUI_Center (out, size, 28, true, line);

	DuelUI_Line (out, size, DU_X, 54, true, "%-14s %7s %9s", "Equipo", "pausas", "seguir");
	for (t = 0, y = 66; t < 2; t++, y += 11)
		DuelUI_Line (out, size, DU_X, y, false, "%-14.14s %7d %9s", team_list[t]->teamname, Ready_PausesLeft (t),
			Ready_WantsResume (t) ? "SI" : "-");

	if (team != READY_PAUSE_REF)
		DuelUI_Center (out, size, 100, false, "Sigue antes si los dos capitanes");
	if (team != READY_PAUSE_REF)
		DuelUI_Center (out, size, 110, false, "eligen Seguir");
}

// lo llama PMenu_Update: false si el menu no es de esta interfaz
qboolean DuelUI_Draw (edict_t *ent, char *out, int size)
{
	pmenuhnd_t	*hnd = ent->client->menu;
	int			i, y, rows = 0, state;

	if (!DuelUI_PanelOpen (ent))
		return false;
	state = du[ent - g_edicts - 1].state;

	Com_sprintf (out, size, "xv 0 yv %i picn " FFA_PIC_SCORE " ", DU_PANEL_Y);

	for (i = 1; i < hnd->num; i++)
		if (hnd->entries[i].SelectFunc)
			rows++;
	y = DU_BOTTOM - 10 - rows * 9;

	if (state == DU_PAUSE && Ready_Paused ())
		DuelUI_Pausa (out, size, ent);
	else
		DuelUI_Sala (out, size, ent, y);
	for (i = 1; i < hnd->num; i++)
	{
		if (!hnd->entries[i].SelectFunc)
			continue;
		DuelUI_Line (out, size, DU_X + 24, y, hnd->cur == i, "%s%s", hnd->cur == i ? "> " : "  ", hnd->entries[i].text);
		y += 9;
	}
	DuelUI_Center (out, size, DU_BOTTOM, false, "[ ] mover    Enter elegir");
	return true;
}

static unsigned DuelUI_Hash (const char *s)
{
	unsigned h = 5381;

	while (*s)
		h = h * 33 + (unsigned char)*s++;
	return h;
}

// rehace las filas sin cerrar el panel y lo manda solo si cambio
static void DuelUI_Refresh (edict_t *ent)
{
	int			n = ent - g_edicts - 1, i, first = -1, keep = -1;
	pmenuhnd_t	*hnd = ent->client->menu;
	void		(*sel)(edict_t *, struct pmenu_s *, int);
	char		string[1400];
	unsigned	h;

	sel = hnd->cur >= 0 ? hnd->entries[hnd->cur].SelectFunc : NULL;
	DuelUI_Rows (ent, du[n].state);
	for (i = 1; i < hnd->num; i++)
	{
		if (!hnd->entries[i].SelectFunc)
			continue;
		if (first < 0)
			first = i;
		if (hnd->entries[i].SelectFunc == sel)
			keep = i;
	}
	hnd->cur = keep >= 0 ? keep : first;

	if (!DuelUI_Draw (ent, string, sizeof(string)))
		return;
	h = DuelUI_Hash (string);
	if (h == du[n].hash)
		return;
	du[n].hash = h;
	gi.WriteByte (svc_layout);
	gi.WriteString (string);
	gi.unicast (ent, true);
}

void DuelUI_Open (edict_t *ent)
{
	int n = ent - g_edicts - 1, state = DuelUI_State ();

	if (!ent->client || ent->ai || state == DU_NONE || n < 0 || n >= MAX_CLIENTS)
		return;
	if (ent->client->menu)
		PMenu_Close (ent);
	du[n].state = state;
	du[n].hash = 0;
	DuelUI_Rows (ent, state);
	PMenu_Open (ent, ent->client->menu_cur, 1, MENU_MAX);
}

// el menu principal y el de equipos pasan a ser la sala. false = abrir el menu de siempre
qboolean DuelUI_Menu (edict_t *ent)
{
	if (du_classic || !ent->client || ent->ai)
		return false;
	if (DuelUI_PanelOpen (ent))
		return true;
	if (DuelUI_State () == DU_NONE)
		return false;
	DuelUI_Open (ent);
	return true;
}

/*
=================
Franja
=================
*/

static void DuelUI_StripLine (char *out, int size, int y, qboolean alt, const char *text)
{
	int len = strlen (out), n = strlen (text);

	Com_sprintf (out + len, size - len, "xv %i yt %i %s \"%s\" ", 160 - n * 4, y, alt ? "string2" : "string", text);
}

static void DuelUI_UpdateStrip (int state)
{
	char		strip[256], line[48];

	strip[0] = '\0';

	if (state == DU_WAITING)
	{
		DuelUI_StripLine (strip, sizeof(strip), 36, true, "CALENTAMIENTO");
		if (!Ready_IsReady (0) && !Ready_IsReady (1))
			Com_sprintf (line, sizeof(line), "Tecla B: menu del duelo");
		else
			Com_sprintf (line, sizeof(line), "Falta %.12s (tecla B)",
				team_list[Ready_IsReady (0) ? 1 : 0]->teamname);
		DuelUI_StripLine (strip, sizeof(strip), 46, false, line);
	}
	else if (state == DU_PAUSE)
		DuelUI_StripLine (strip, sizeof(strip), 36, true, "EN PAUSA (tecla B)");

	if (strcmp (strip, du_strip))
	{
		strcpy (du_strip, strip);
		Killfeed_SetExtra (du_strip);
	}
}

// cada frame: franja, abrir y cerrar solos los paneles y refrescarlos
void DuelUI_RunFrame (void)
{
	int			i, n, state, team, serial;
	edict_t		*e;
	qboolean	idle;

	if (level.framenum % 5)
		return;
	state = DuelUI_State ();
	DuelUI_UpdateStrip (state);
	serial = Ready_PauseSerial ();

	for (i = 1; i <= game.maxclients && i <= MAX_CLIENTS; i++)
	{
		e = g_edicts + i;
		n = i - 1;
		if (!e->inuse || !e->client || e->ai)
			continue;
		if (state != DU_WAITING)
			du[n].auto_team = 0;

		if (DuelUI_PanelOpen (e))
		{
			// la sala y la pausa se cierran solas cuando pasa su momento
			if (state == DU_NONE || (state != du[n].state && (du[n].state == DU_WAITING || du[n].state == DU_PAUSE)))
				PMenu_Close (e);
			else
			{
				du[n].state = state;
				DuelUI_Refresh (e);
				continue;
			}
		}

		team = Ready_TeamOfPlayer (e);
		if (team < 0)
		{
			du[n].auto_team = 0;
			continue;
		}
		// libre: sin otro menu ni pantalla encima y ya aparecio en el mapa
		idle = !e->client->menu && (e->client->layout_type == SHOW_NONE || e->client->layout_type == SHOW_MEDIC_SCREEN);
		if (!idle)
			continue;

		if (state == DU_WAITING && du[n].auto_team != team + 1 && !e->client->limbo_mode)
		{
			du[n].auto_team = team + 1;
			DuelUI_Open (e);
		}
		else if (state == DU_PAUSE && du[n].auto_pause != serial)
		{
			du[n].auto_pause = serial;
			DuelUI_Open (e);
		}
	}
}
