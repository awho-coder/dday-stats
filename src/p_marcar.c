/*
Marcar (ping estilo Apex): comando "marcar" (cvar marcar, 0 = apagado).

El jugador apunta y marca: si en la mira hay un enemigo vivo, marca de ENEMIGO ("!" rojo, marcar_tiempo_enemigo
segundos, en el punto donde estaba: no lo sigue); si no, marca de LUGAR (flecha amarilla con la punta en el punto,
marcar_tiempo segundos). Arriba del simbolo van los metros desde quien mira. Solo la ven los companeros (y
los observadores que siguen a uno de ellos), por encima de las paredes, y suena un aviso para ellos.
Al que la apunta se le vuelve semitransparente (marcar_transparente 1 suave, 2 fuerte), para ver lo que hay detras.
Contra el spam (solo en partidas publicas, no en duelo ni torneo): mas de marcar_spam marcas en marcar_spam_tiempo
segundos dejan al jugador marcar_spam_castigo segundos sin poder marcar.

Una marca son 4 entidades en el mismo punto: el simbolo y 3 caracteres (centenas, decenas, unidades + "m").
Como cada companero ve su propia distancia, el estado de cada entidad se arma para cada cliente con la extension
de Q2PRO GetGameAPIEx (Q2PRO 0b2ef475, inc/shared/gameext.h):
  EntityVisibleToClient    solo al equipo de la marca; las centenas y decenas solo si hacen falta
  CustomizeEntityToClient  angulos hacia ese cliente (el cartel le da la cara), cuadro = caracter y escala
Sin esa extension (otro server) no se crean marcas: las veria el enemigo.

Para que llegue aunque no este en el PVS de quien mira, la entidad se enlaza con una caja del tamano del mapa
(SOLID_NOT): toca tantas hojas que el server la da por visible desde cualquier lado (num_clusters = -1); salvo
detras de una puerta con areaportal cerrada. El cliente la dibuja encima de las paredes por RF_DEPTHHACK.

Las demos MVD no pasan por la extension: ven el estado base, el cuadro 0 de los modelos, que esta vacio.

Modelos y sonidos: tools/assets/gen_marcar_assets.py (los cuadros y las escalas deben coincidir).

Cruces de heridos para el Medic (cvar medic_marca, 0 = apagado; mas abajo, "cruces de heridos"): una cruz con
los metros sobre cada companero herido, que lo sigue; solo la ven los Medics de su equipo (los medic_marca_max
mas cercanos a cada uno). Pulsa cuando el herido pide medico (comando "medic" o "shout medic..."), y a los
Medics les suena un aviso. Con medic_marca prendido se apaga la pantalla vieja de heridos (Medic_Screen).
*/

#include "g_local.h"

#define MARCAR_SYMBOL_MODEL		"models/marcar/simbolo/tris.md2"
static char *marcar_number_models[3] =	// centenas, decenas, unidades (con la "m")
{
	"models/marcar/centenas/tris.md2",
	"models/marcar/decenas/tris.md2",
	"models/marcar/unidades/tris.md2"
};
#define MARCAR_PLACE_SOUND		"marcar/lugar.wav"
#define MARCAR_ENEMY_SOUND		"marcar/enemigo.wav"

#define MARCAR_SCALES			46		// ESCALAS del generador
#define MARCAR_U0				0.05	// U0: unidad de dibujo de la escala 0 (el simbolo mide 7)
#define MARCAR_STEP				1.15	// PASO: de una escala a la siguiente
#define MARCAR_SIZE				0.018	// alto del simbolo / distancia, con fov 90 y marcar_tamano 1

// el resto se ajusta con cvars (g_save.c): marcar_tiempo, marcar_tiempo_enemigo, marcar_espera, marcar_alcance,
// marcar_enemigo, marcar_paredes, marcar_distancia, marcar_volumen, marcar_tamano, marcar_metro,
// marcar_transparente, marcar_transparente_radio, marcar_spam, marcar_spam_tiempo, marcar_spam_castigo
#define MARCAR_MAX_CLIENTS		256
#define MARCAR_SPAM_MAX			10		// tope de marcar_spam (las marcas recientes que se recuerdan)
#define MARCAR_PARTS			4		// simbolo, centenas, decenas, unidades

#define MARCAR_KIND_PLACE		0
#define MARCAR_KIND_ENEMY		1

// los campos de la entidad que usa la marca
#define m_team		style		// indice del equipo (team_on->index)
#define m_kind		count		// MARCAR_KIND_*
#define m_part		dmg			// 0 simbolo, 1 centenas, 2 decenas, 3 unidades
#define m_owner		sounds		// numero de edict de quien marco
#define m_until		delay		// level.time en que se borra

// --- extension de Q2PRO (copia de inc/shared/gameext.h, version 3) ---
#define MARCAR_GAME_API_VERSION_EX	3

typedef struct
{
	entity_state_t	s;		// en el server sigue entity_state_extension_t, que no tocamos (solo protocolo extendido)
} marcar_customize_t;

typedef struct
{
	unsigned int	apiversion;
	unsigned int	structsize;
	// siguen funciones que no usamos
} marcar_import_ex_t;

typedef struct
{
	unsigned int	apiversion;
	unsigned int	structsize;
	void		*(*GetExtension) (const char *name);
	qboolean	(*CanSave) (void);
	void		(*PrepFrame) (void);
	void		(*RestartFilesystem) (void);
	qboolean	(*CustomizeEntityToClient) (edict_t *client, edict_t *ent, marcar_customize_t *temp);
	qboolean	(*EntityVisibleToClient) (edict_t *client, edict_t *ent);
} marcar_export_ex_t;

static char		marcar_classname[] = "marca";
static qboolean	marcar_ext;					// el server llamo GetGameAPIEx con la version que sirve
static edict_t	*marcar_ents[MARCAR_MAX_CLIENTS][MARCAR_PARTS];
static float	marcar_next[MARCAR_MAX_CLIENTS];
static float	marcar_recent[MARCAR_MAX_CLIENTS][MARCAR_SPAM_MAX];	// level.time de las ultimas marcas (spam)
static float	marcar_blocked[MARCAR_MAX_CLIENTS];		// level.time hasta el que no puede marcar (spam)

// cruces de heridos (ver abajo)
#define MEDICMARCA_CROSS_MODEL	"models/marcar/cruz/tris.md2"
#define MEDICMARCA_SOUND		"marcar/medico.wav"
#define MEDICMARCA_PULSE		0.3		// segundos de cada mitad del pulso al pedir medico

static char		medicmarca_classname[] = "medic_marca";
static edict_t	*medicmarca_ents[MARCAR_MAX_CLIENTS][MARCAR_PARTS];	// [herido]
static float	medicmarca_call[MARCAR_MAX_CLIENTS];		// level.time hasta el que pulsa (pidio medico)
static float	medicmarca_sound_next[MARCAR_MAX_CLIENTS];
static byte		medicmarca_allowed[MARCAR_MAX_CLIENTS][MARCAR_MAX_CLIENTS];	// [Medic][herido]: entre sus mas cercanos


// el equipo de las marcas que ve este cliente: el suyo, o el del jugador que sigue un observador; -1 ninguno
static int Marcar_ViewerTeam (edict_t *clent)
{
	gclient_t	*cl = clent->client;
	edict_t		*target;

	if (!cl)
		return -1;

	target = cl->chasetarget;
	if (target && target->inuse && target->client && target->client->resp.team_on)
		return target->client->resp.team_on->index;

	if (clent->flyingnun || !cl->resp.team_on || !cl->resp.mos)
		return -1;
	return cl->resp.team_on->index;
}

static void Marcar_Eye (edict_t *clent, vec3_t eye)
{
	VectorCopy (clent->s.origin, eye);
	eye[2] += clent->viewheight;
}

// el valor de un cvar, o def si no existe o es menor que min
static float Marcar_Value (cvar_t *cvar, float def, float min)
{
	return (cvar && cvar->value >= min) ? cvar->value : def;
}

static int Marcar_Meters (float dist)
{
	float	unit = (marcar_metro && marcar_metro->value > 0) ? marcar_metro->value : 32;
	int		m = (int)(dist / unit + 0.5);

	return (m > 999) ? 999 : m;
}

// alto del simbolo / distancia para este cliente: fijo en la pantalla, se achica con el zoom (la mira del sniper
// baja el fov)
static float Marcar_Height (edict_t *clent, cvar_t *tamano)
{
	float	size = (tamano && tamano->value > 0) ? tamano->value : 1;
	float	fov = (clent->client && clent->client->ps.fov >= 1 && clent->client->ps.fov < 179) ?
				  clent->client->ps.fov : 90;

	return MARCAR_SIZE * size * tan (fov * (M_PI / 360));
}

// la escala para que se vea siempre del mismo tamano en la pantalla: crece con la distancia
static int Marcar_Scale (edict_t *clent, float dist, cvar_t *tamano)
{
	float	u = Marcar_Height (clent, tamano) * dist / 7.0;
	int		s;

	if (u <= MARCAR_U0)
		return 0;
	s = (int)(log (u / MARCAR_U0) / log (MARCAR_STEP) + 0.5);
	return (s >= MARCAR_SCALES) ? MARCAR_SCALES - 1 : s;
}

// el Medic por el que mira este cliente: el mismo si es un Medic que juega, o el que sigue un observador
static edict_t *MedicMarca_Viewer (edict_t *clent)
{
	gclient_t	*cl = clent->client;
	edict_t		*medic = clent;

	if (!cl)
		return NULL;
	if (cl->chasetarget && cl->chasetarget->inuse && cl->chasetarget->client)
		medic = cl->chasetarget;
	else if (clent->flyingnun)
		return NULL;
	if (!medic->client->resp.team_on || medic->client->resp.mos != MEDIC)
		return NULL;
	return medic;
}

// el simbolo siempre; los caracteres de los metros solo si hacen falta para la distancia de este cliente
static qboolean Marcar_PartVisible (edict_t *clent, edict_t *ent, cvar_t *distancia)
{
	vec3_t	eye;
	int		m;

	if (ent->m_part == 0)
		return true;
	if (!Marcar_Value (distancia, 1, 0))
		return false;	// sin metros
	if (ent->m_part == 3)
		return true;

	Marcar_Eye (clent, eye);
	VectorSubtract (eye, ent->s.origin, eye);
	m = Marcar_Meters (VectorLength (eye));
	return (ent->m_part == 1) ? (m >= 100) : (m >= 10);
}

// este cliente apunta a la marca: su mira cae a menos de marcar_transparente_radio alturas del simbolo del centro
// de la marca (el simbolo y los metros: 7 unidades de dibujo sobre el origen; 3.5 sin los metros). Con
// marcar_transparente_arma, solo apuntando con el arma (mouse2, client->aim; el observador, si el que sigue apunta)
static qboolean Marcar_Aimed (edict_t *clent, edict_t *ent)
{
	float	radio = Marcar_Value (marcar_transparente_radio, 8, 0), h, along, len;
	vec3_t	eye, v, forward;
	edict_t	*player = clent;

	if (!clent->client || !Marcar_Value (marcar_transparente, 1, 0) || radio <= 0)
		return false;
	if (Marcar_Value (marcar_transparente_arma, 1, 0))
	{
		// en un observador, client->aim es el modo de la camara: lo que vale es el jugador que sigue
		if (clent->client->chasetarget)
			player = clent->client->chasetarget;
		else if (clent->flyingnun)
			return false;
		if (!player->inuse || !player->client || !player->client->aim)
			return false;
	}

	h = Marcar_Height (clent, marcar_tamano);
	Marcar_Eye (clent, eye);
	VectorSubtract (ent->s.origin, eye, v);
	v[2] += h * VectorLength (v) * (Marcar_Value (marcar_distancia, 1, 0) ? 1.0 : 0.5);

	AngleVectors (clent->client->ps.viewangles, forward, NULL, NULL);
	along = DotProduct (v, forward);
	if (along <= 0)
		return false;	// detras
	len = VectorLength (v);
	return sqrt (fmax (len * len - along * along, 0)) <= radio * h * along;
}

static qboolean Marcar_EntityVisibleToClient (edict_t *clent, edict_t *ent)
{
	edict_t	*medic;

	if (ent->classname == marcar_classname)
	{
		if (!marcar->value || level.intermissiontime || Marcar_ViewerTeam (clent) != ent->m_team)
			return false;
		return Marcar_PartVisible (clent, ent, marcar_distancia);
	}

	if (ent->classname == medicmarca_classname)
	{
		medic = MedicMarca_Viewer (clent);
		if (!medic || !medic_marca->value || level.intermissiontime ||
			medic->client->resp.team_on->index != ent->m_team || medic - g_edicts == ent->m_owner ||
			!medicmarca_allowed[medic - g_edicts - 1][ent->m_owner - 1])
			return false;
		return Marcar_PartVisible (clent, ent, medic_marca_distancia);
	}

	return true;
}

static qboolean Marcar_CustomizeEntityToClient (edict_t *clent, edict_t *ent, marcar_customize_t *temp)
{
	vec3_t	dir;
	float	dist;
	int		scale, m, digit;
	cvar_t	*tamano;

	if (ent->classname == marcar_classname)
		tamano = marcar_tamano;
	else if (ent->classname == medicmarca_classname)
		tamano = medic_marca_tamano;
	else
		return false;

	Marcar_Eye (clent, dir);
	VectorSubtract (dir, ent->s.origin, dir);
	dist = VectorLength (dir);
	scale = Marcar_Scale (clent, dist, tamano);

	temp->s = ent->s;
	temp->s.angles[PITCH] = 0;
	temp->s.angles[YAW] = (dir[0] || dir[1]) ? atan2 (dir[1], dir[0]) * (180 / M_PI) : 0;
	temp->s.angles[ROLL] = 0;
	if (ent->classname == marcar_classname && Marcar_Aimed (clent, ent))
	{
		// para ver lo que hay detras. Sin las extensiones de protocolo, los clientes solo dibujan dos niveles:
		// RF_TRANSLUCENT 70% opaca, EF_SPHERETRANS 30% (con EF_TRACKERTRAIL seria 60%, pero suma particulas)
		temp->s.renderfx |= RF_TRANSLUCENT;
		if (marcar_transparente->value >= 2)
			temp->s.effects |= EF_SPHERETRANS;
	}

	if (ent->m_part == 0)
		temp->s.frame = 1 + ent->m_kind * MARCAR_SCALES + scale;
	else
	{
		m = Marcar_Meters (dist);
		digit = (ent->m_part == 1) ? (m / 100) % 10 : (ent->m_part == 2) ? (m / 10) % 10 : m % 10;
		temp->s.frame = 1 + scale * 10 + digit;
	}
	return true;
}

static const marcar_export_ex_t marcar_export_ex =
{
	MARCAR_GAME_API_VERSION_EX,
	sizeof (marcar_export_ex_t),
	NULL,
	NULL,
	NULL,
	NULL,
	Marcar_CustomizeEntityToClient,
	Marcar_EntityVisibleToClient
};

// la llama Q2PRO al cargar la DLL, despues de GetGameAPI y antes de Init
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility ("default")))
#endif
const marcar_export_ex_t *GetGameAPIEx (const marcar_import_ex_t *import)
{
	if (!import || import->apiversion < MARCAR_GAME_API_VERSION_EX)
		return NULL;	// sin EntityVisibleToClient: sin marcas
	marcar_ext = true;
	return &marcar_export_ex;
}


// --- marcas ---

static qboolean Marcar_IsOurs (edict_t *e, int owner)
{
	return e && e->inuse && e->classname == marcar_classname && e->m_owner == owner;
}

static void Marcar_Remove (int n)
{
	int	i;

	for (i = 0; i < MARCAR_PARTS; i++)
	{
		if (Marcar_IsOurs (marcar_ents[n][i], n + 1))
			G_FreeEdict (marcar_ents[n][i]);
		marcar_ents[n][i] = NULL;
	}
}

static void Marcar_Think (edict_t *self)
{
	edict_t	*owner = g_edicts + self->m_owner;

	if (level.time >= self->m_until || !owner->inuse || !owner->client || owner->flyingnun ||
		!owner->client->resp.team_on || owner->client->resp.team_on->index != self->m_team)
	{
		Marcar_Remove (self->m_owner - 1);
		return;
	}
	self->nextthink = level.time + 0.2;
}

static edict_t *Marcar_SpawnPart (edict_t *owner, vec3_t pos, int team, int kind, int part, int model,
								  char *classname, cvar_t *paredes)
{
	edict_t	*e = G_Spawn ();

	e->classname = classname;
	e->movetype = MOVETYPE_NONE;
	e->solid = SOLID_NOT;
	e->s.modelindex = model;
	e->s.renderfx = RF_FULLBRIGHT;
	e->s.frame = 0;			// vacio: es lo que ven las demos
	e->m_team = team;
	e->m_kind = kind;
	e->m_part = part;
	e->m_owner = owner - g_edicts;
	VectorCopy (pos, e->s.origin);
	if (Marcar_Value (paredes, 1, 0))
	{
		e->s.renderfx |= RF_DEPTHHACK;				// encima de las paredes
		VectorSet (e->mins, -8192, -8192, -8192);	// y que el server la mande fuera del PVS (ver arriba)
		VectorSet (e->maxs, 8192, 8192, 8192);
	}
	gi.linkentity (e);
	return e;
}

static void Marcar_Sound (int team, vec3_t pos, int sound)
{
	edict_t	*cl;
	int		i, volume = (int)(Marcar_Value (marcar_volumen, 0.9, 0) * 255);

	if (volume <= 0)
		return;		// sin sonido
	if (volume > 255)
		volume = 255;

	for (i = 1; i <= maxclients->value; i++)
	{
		cl = g_edicts + i;
		if (!cl->inuse || !cl->client || cl->ai || Marcar_ViewerTeam (cl) != team)
			continue;

		gi.WriteByte (svc_sound);
		gi.WriteByte (1 | 2 | 4);				// SND_VOLUME | SND_ATTENUATION | SND_POS
		gi.WriteByte (sound);
		gi.WriteByte (volume);
		gi.WriteByte (ATTN_NONE * 64);			// se oye igual en todo el mapa
		gi.WritePosition (pos);
		gi.unicast (cl, false);
	}
}

void Marcar_Precache (void)
{
	int	i, j;

	for (i = 0; i < MARCAR_MAX_CLIENTS; i++)
	{
		marcar_ents[i][0] = marcar_ents[i][1] = marcar_ents[i][2] = marcar_ents[i][3] = NULL;
		marcar_next[i] = marcar_blocked[i] = 0;
		for (j = 0; j < MARCAR_SPAM_MAX; j++)
			marcar_recent[i][j] = -1000;
		medicmarca_ents[i][0] = medicmarca_ents[i][1] = medicmarca_ents[i][2] = medicmarca_ents[i][3] = NULL;
		medicmarca_call[i] = medicmarca_sound_next[i] = 0;
	}
	memset (medicmarca_allowed, 0, sizeof (medicmarca_allowed));

	if ((marcar && marcar->value) || (medic_marca && medic_marca->value))
		for (i = 0; i < 3; i++)
			gi.modelindex (marcar_number_models[i]);
	if (marcar && marcar->value)
	{
		gi.modelindex (MARCAR_SYMBOL_MODEL);
		gi.soundindex (MARCAR_PLACE_SOUND);
		gi.soundindex (MARCAR_ENEMY_SOUND);
	}
	if (medic_marca && medic_marca->value)
	{
		gi.modelindex (MEDICMARCA_CROSS_MODEL);
		gi.soundindex (MEDICMARCA_SOUND);
	}
}

static qboolean Marcar_IsEnemy (edict_t *ent, edict_t *other)
{
	return other && other != ent && other->inuse && other->client && other->health > 0 && !other->deadflag &&
		   !other->flyingnun && other->client->resp.team_on && other->client->resp.mos &&
		   other->client->resp.team_on->index != ent->client->resp.team_on->index;
}

// duelo o torneo: ahi no hay limite de spam (es para los servers publicos)
static qboolean Marcar_IsMatch (void)
{
	return tournament->value || Torneo_Active () || !Q_stricmp (gi.cvar ("stats_mode", "public", 0)->string, "duel");
}

// se paso del limite de marcas seguidas (marcar_spam en marcar_spam_tiempo): queda marcar_spam_castigo sin marcar
static qboolean Marcar_Spam (edict_t *ent, int n)
{
	int		limit = (int)Marcar_Value (marcar_spam, 3, 0), i, count = 0;
	float	window = Marcar_Value (marcar_spam_tiempo, 5, 0), wait;

	if (limit <= 0 || Marcar_IsMatch ())
		return false;	// sin limite
	if (limit > MARCAR_SPAM_MAX)
		limit = MARCAR_SPAM_MAX;
	if (level.time < marcar_blocked[n])
		return true;

	for (i = 0; i < MARCAR_SPAM_MAX; i++)
		if (level.time - marcar_recent[n][i] < window)
			count++;
	if (count < limit)
		return false;

	wait = Marcar_Value (marcar_spam_castigo, 5, 0);
	marcar_blocked[n] = level.time + wait;
	if (wait > 0)
		safe_cprintf (ent, PRINT_HIGH, "Demasiadas marcas: espera %d segundos.\n", (int)ceil (wait));
	return true;
}

// recuerda la marca para el limite de spam (pisa la mas vieja)
static void Marcar_SpamAdd (int n)
{
	int	i, oldest = 0;

	for (i = 1; i < MARCAR_SPAM_MAX; i++)
		if (marcar_recent[n][i] < marcar_recent[n][oldest])
			oldest = i;
	marcar_recent[n][oldest] = level.time;
}

// comando "marcar" (bind mouse3 marcar); "marcar quitar" borra la marca propia
void Marcar_Cmd (edict_t *ent)
{
	gclient_t	*client = ent->client;
	vec3_t		start, end, forward, pos, mins = {-8, -8, -8}, maxs = {8, 8, 8};
	trace_t		tr;
	edict_t		*enemy = NULL;
	int			n, team, kind, sym, i;

	if (!client || ent->ai)
		return;
	n = ent - g_edicts - 1;
	if (n < 0 || n >= MARCAR_MAX_CLIENTS)
		return;

	if (!marcar || !marcar->value)
	{
		safe_cprintf (ent, PRINT_HIGH, "Las marcas estan apagadas en este server.\n");
		return;
	}
	if (!marcar_ext)
	{
		safe_cprintf (ent, PRINT_HIGH, "Las marcas necesitan un server Q2PRO.\n");
		return;
	}
	if (G_IsFFA ())
	{
		safe_cprintf (ent, PRINT_HIGH, "No hay marcas en Free For All.\n");
		return;
	}
	if (ent->flyingnun || !client->resp.team_on || !client->resp.mos || ent->deadflag || ent->health <= 0 ||
		client->sleeping || level.intermissiontime)
		return;

	if (!Q_stricmp (gi.argv (1), "quitar") || !Q_stricmp (gi.argv (1), "borrar"))
	{
		Marcar_Remove (n);
		return;
	}

	if (level.time < marcar_next[n] || Marcar_Spam (ent, n))
		return;

	Marcar_Eye (ent, start);
	AngleVectors (client->v_angle, forward, NULL, NULL);
	VectorMA (start, Marcar_Value (marcar_alcance, 8192, 1), forward, end);

	tr = gi.trace (start, NULL, NULL, end, ent, MASK_SHOT);
	if (!Marcar_Value (marcar_enemigo, 1, 0))
		;	// sin marcas de enemigo: donde apunta, aunque sea un enemigo
	else if (Marcar_IsEnemy (ent, tr.ent))
		enemy = tr.ent;
	else
	{
		// un poco de margen para el enemigo (una caja chica): como el ident
		trace_t	tr2 = gi.trace (start, mins, maxs, end, ent, MASK_SHOT);

		if (Marcar_IsEnemy (ent, tr2.ent))
			enemy = tr2.ent;
	}

	if (enemy)
	{
		kind = MARCAR_KIND_ENEMY;
		VectorCopy (enemy->s.origin, pos);
		pos[2] = enemy->absmax[2] + 6;	// el "!" sobre su cabeza
	}
	else
	{
		if (tr.fraction >= 1.0 || tr.allsolid || (tr.surface && (tr.surface->flags & SURF_SKY)))
			return;		// al cielo o muy lejos: nada que marcar
		kind = MARCAR_KIND_PLACE;
		VectorMA (tr.endpos, 2, tr.plane.normal, pos);	// la punta de la flecha en el punto
	}

	if (!Healthpack_EdictsLeft ())
		return;

	Marcar_Remove (n);	// una marca por jugador
	marcar_next[n] = level.time + Marcar_Value (marcar_espera, 1, 0);
	Marcar_SpamAdd (n);

	team = client->resp.team_on->index;
	sym = gi.modelindex (MARCAR_SYMBOL_MODEL);
	marcar_ents[n][0] = Marcar_SpawnPart (ent, pos, team, kind, 0, sym, marcar_classname, marcar_paredes);
	for (i = 1; i < MARCAR_PARTS; i++)
		marcar_ents[n][i] = Marcar_SpawnPart (ent, pos, team, kind, i, gi.modelindex (marcar_number_models[i - 1]),
											  marcar_classname, marcar_paredes);

	marcar_ents[n][0]->m_until = level.time + (kind == MARCAR_KIND_ENEMY ?
		Marcar_Value (marcar_tiempo_enemigo, 5, 0.1) : Marcar_Value (marcar_tiempo, 6, 0.1));
	marcar_ents[n][0]->think = Marcar_Think;
	marcar_ents[n][0]->nextthink = level.time + 0.2;

	Marcar_Sound (team, pos, gi.soundindex (kind == MARCAR_KIND_ENEMY ? MARCAR_ENEMY_SOUND : MARCAR_PLACE_SOUND));
}


/*
=================
Cruces de heridos (medic_marca)

MedicMarca_RunFrame, en cada frame: a cada companero herido (vida < medic_marca_vida y menos que su maximo) le
pone las 4 entidades de una marca (cruz + metros) sobre la cabeza y las mueve con el; las borra al curarse,
morir o salir. Como la caja enorme ya las hace visibles en todo el mapa, moverlas no necesita gi.linkentity
(solo sin medic_marca_paredes, con la caja normal). Despues arma, para cada Medic, cuales son sus
medic_marca_max heridos mas cercanos (los unicos que ve).
=================
*/

static void MedicMarca_Remove (int n)
{
	int	i;

	for (i = 0; i < MARCAR_PARTS; i++)
	{
		edict_t	*e = medicmarca_ents[n][i];

		if (e && e->inuse && e->classname == medicmarca_classname && e->m_owner == n + 1)
			G_FreeEdict (e);
		medicmarca_ents[n][i] = NULL;
	}
}

static qboolean MedicMarca_Wounded (edict_t *e)
{
	float	limit = Marcar_Value (medic_marca_vida, 100, 1);

	return e->inuse && e->client && !e->flyingnun && e->client->resp.team_on && e->client->resp.mos &&
		   e->health > 0 && !e->deadflag && e->health < limit && e->health < e->max_health;
}

void MedicMarca_RunFrame (void)
{
	int		i, j, k, n = (int)maxclients->value, max, best, team, style;
	edict_t	*e, *medic;
	vec3_t	pos, d;
	float	dist[MARCAR_MAX_CLIENTS], bestd;
	byte	*allowed;
	qboolean	on = marcar_ext && medic_marca && medic_marca->value && !G_IsFFA () && !level.intermissiontime;

	if (n > MARCAR_MAX_CLIENTS)
		n = MARCAR_MAX_CLIENTS;

	for (i = 0; i < n; i++)
	{
		e = g_edicts + 1 + i;
		if (!on || !MedicMarca_Wounded (e))
		{
			if (medicmarca_ents[i][0])
				MedicMarca_Remove (i);
			continue;
		}

		team = e->client->resp.team_on->index;
		if (medicmarca_ents[i][0] && (!medicmarca_ents[i][0]->inuse || medicmarca_ents[i][0]->m_team != team))
			MedicMarca_Remove (i);	// cambio de equipo

		VectorCopy (e->s.origin, pos);
		pos[2] = e->absmax[2] + 8;	// sobre la cabeza
		style = (medicmarca_call[i] > level.time && fmod (level.time, 2 * MEDICMARCA_PULSE) >= MEDICMARCA_PULSE);

		if (!medicmarca_ents[i][0])
		{
			if (!Healthpack_EdictsLeft ())
				continue;
			medicmarca_ents[i][0] = Marcar_SpawnPart (e, pos, team, style, 0, gi.modelindex (MEDICMARCA_CROSS_MODEL),
													  medicmarca_classname, medic_marca_paredes);
			for (j = 1; j < MARCAR_PARTS; j++)
				medicmarca_ents[i][j] = Marcar_SpawnPart (e, pos, team, style, j,
														  gi.modelindex (marcar_number_models[j - 1]),
														  medicmarca_classname, medic_marca_paredes);
			continue;
		}

		for (j = 0; j < MARCAR_PARTS; j++)
		{
			edict_t	*p = medicmarca_ents[i][j];

			if (!p)
				continue;
			p->m_kind = style;
			VectorCopy (pos, p->s.origin);
			if (p->mins[0] > -4096)
				gi.linkentity (p);	// caja normal (sin paredes): hay que volver a enlazarla
		}
	}

	// para cada Medic, sus heridos mas cercanos
	max = (int)Marcar_Value (medic_marca_max, 4, 0);
	for (i = 0; i < n; i++)
	{
		allowed = medicmarca_allowed[i];
		memset (allowed, 0, n);
		medic = g_edicts + 1 + i;
		if (!on || !medic->inuse || !medic->client || !medic->client->resp.team_on ||
			medic->client->resp.mos != MEDIC)
			continue;

		team = medic->client->resp.team_on->index;
		for (j = 0; j < n; j++)
		{
			dist[j] = -1;
			if (j == i || !medicmarca_ents[j][0] || medicmarca_ents[j][0]->m_team != team)
				continue;
			VectorSubtract (g_edicts[1 + j].s.origin, medic->s.origin, d);
			dist[j] = VectorLength (d);
		}

		for (k = 0; max == 0 || k < max; k++)
		{
			best = -1;
			bestd = 0;
			for (j = 0; j < n; j++)
				if (dist[j] >= 0 && (best < 0 || dist[j] < bestd))
				{
					best = j;
					bestd = dist[j];
				}
			if (best < 0)
				break;
			allowed[best] = 1;
			dist[best] = -1;
		}
	}
}

// pidio medico (comando "medic" o "shout medic..."): su cruz pulsa y a los Medics de su equipo les suena un aviso
void MedicMarca_Call (edict_t *ent)
{
	int		n = ent - g_edicts - 1, i, volume, team;
	edict_t	*cl, *medic;

	if (!marcar_ext || !medic_marca || !medic_marca->value || n < 0 || n >= MARCAR_MAX_CLIENTS ||
		!MedicMarca_Wounded (ent))
		return;

	medicmarca_call[n] = level.time + Marcar_Value (medic_llamar_tiempo, 5, 0);

	volume = (int)(Marcar_Value (medic_llamar_volumen, 0.9, 0) * 255);
	if (volume <= 0 || level.time < medicmarca_sound_next[n])
		return;
	if (volume > 255)
		volume = 255;
	medicmarca_sound_next[n] = level.time + 2;
	team = ent->client->resp.team_on->index;

	for (i = 1; i <= maxclients->value; i++)
	{
		cl = g_edicts + i;
		if (cl == ent || !cl->inuse || !cl->client || cl->ai)
			continue;
		medic = MedicMarca_Viewer (cl);
		if (!medic || medic == ent || medic->client->resp.team_on->index != team)
			continue;

		gi.WriteByte (svc_sound);
		gi.WriteByte (1 | 2 | 4);				// SND_VOLUME | SND_ATTENUATION | SND_POS
		gi.WriteByte (gi.soundindex (MEDICMARCA_SOUND));
		gi.WriteByte (volume);
		gi.WriteByte (ATTN_NONE * 64);
		gi.WritePosition (ent->s.origin);
		gi.unicast (cl, false);
	}
}

// "sv medic_llamar" (para probar con bots, que no piden medico): todos los heridos piden medico
void MedicMarca_CallAll (void)
{
	int	i, count = 0;

	for (i = 1; i <= maxclients->value && i <= MARCAR_MAX_CLIENTS; i++)
		if (MedicMarca_Wounded (g_edicts + i))
		{
			MedicMarca_Call (g_edicts + i);
			count++;
		}
	safe_cprintf (NULL, PRINT_HIGH, "medic_llamar: %d heridos piden medico%s\n", count,
				  (medic_marca && medic_marca->value) ? "" : " (medic_marca esta en 0)");
}
