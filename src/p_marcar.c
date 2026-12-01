/*
Marcar (ping estilo Apex): comando "marcar" (cvar marcar, 0 = apagado).

El jugador apunta y marca: si en la mira hay un enemigo vivo, marca de ENEMIGO ("!" rojo, marcar_tiempo_enemigo
segundos, en el punto donde estaba: no lo sigue); si no, marca de LUGAR (flecha amarilla con la punta en el punto,
marcar_tiempo segundos). Arriba del simbolo van los metros desde quien mira. Solo la ven los companeros (y
los observadores que siguen a uno de ellos), por encima de las paredes, y suena un aviso para ellos.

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
// marcar_enemigo, marcar_paredes, marcar_distancia, marcar_volumen, marcar_tamano, marcar_metro
#define MARCAR_MAX_CLIENTS		256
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

// la escala para que se vea siempre del mismo tamano en la pantalla: crece con la distancia y se achica con el
// zoom (la mira del sniper baja el fov)
static int Marcar_Scale (edict_t *clent, float dist)
{
	float	size = (marcar_tamano && marcar_tamano->value > 0) ? marcar_tamano->value : 1;
	float	fov = (clent->client && clent->client->ps.fov >= 1 && clent->client->ps.fov < 179) ?
				  clent->client->ps.fov : 90;
	float	u = MARCAR_SIZE * size * dist * tan (fov * (M_PI / 360)) / 7.0;
	int		s;

	if (u <= MARCAR_U0)
		return 0;
	s = (int)(log (u / MARCAR_U0) / log (MARCAR_STEP) + 0.5);
	return (s >= MARCAR_SCALES) ? MARCAR_SCALES - 1 : s;
}

static qboolean Marcar_EntityVisibleToClient (edict_t *clent, edict_t *ent)
{
	vec3_t	eye;
	int		m;

	if (ent->classname != marcar_classname)
		return true;
	if (!marcar->value || level.intermissiontime || Marcar_ViewerTeam (clent) != ent->m_team)
		return false;
	if (ent->m_part == 0)
		return true;
	if (!Marcar_Value (marcar_distancia, 1, 0))
		return false;	// sin metros
	if (ent->m_part == 3)
		return true;

	Marcar_Eye (clent, eye);
	VectorSubtract (eye, ent->s.origin, eye);
	m = Marcar_Meters (VectorLength (eye));
	return (ent->m_part == 1) ? (m >= 100) : (m >= 10);
}

static qboolean Marcar_CustomizeEntityToClient (edict_t *clent, edict_t *ent, marcar_customize_t *temp)
{
	vec3_t	dir;
	float	dist;
	int		scale, m, digit;

	if (ent->classname != marcar_classname)
		return false;

	Marcar_Eye (clent, dir);
	VectorSubtract (dir, ent->s.origin, dir);
	dist = VectorLength (dir);
	scale = Marcar_Scale (clent, dist);

	temp->s = ent->s;
	temp->s.angles[PITCH] = 0;
	temp->s.angles[YAW] = (dir[0] || dir[1]) ? atan2 (dir[1], dir[0]) * (180 / M_PI) : 0;
	temp->s.angles[ROLL] = 0;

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

static edict_t *Marcar_SpawnPart (edict_t *owner, vec3_t pos, int team, int kind, int part, int model)
{
	edict_t	*e = G_Spawn ();

	e->classname = marcar_classname;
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
	if (Marcar_Value (marcar_paredes, 1, 0))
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
	int	i;

	for (i = 0; i < MARCAR_MAX_CLIENTS; i++)
	{
		marcar_ents[i][0] = marcar_ents[i][1] = marcar_ents[i][2] = marcar_ents[i][3] = NULL;
		marcar_next[i] = 0;
	}

	if (!marcar || !marcar->value)
		return;
	gi.modelindex (MARCAR_SYMBOL_MODEL);
	for (i = 0; i < 3; i++)
		gi.modelindex (marcar_number_models[i]);
	gi.soundindex (MARCAR_PLACE_SOUND);
	gi.soundindex (MARCAR_ENEMY_SOUND);
}

static qboolean Marcar_IsEnemy (edict_t *ent, edict_t *other)
{
	return other && other != ent && other->inuse && other->client && other->health > 0 && !other->deadflag &&
		   !other->flyingnun && other->client->resp.team_on && other->client->resp.mos &&
		   other->client->resp.team_on->index != ent->client->resp.team_on->index;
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

	if (level.time < marcar_next[n])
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

	team = client->resp.team_on->index;
	sym = gi.modelindex (MARCAR_SYMBOL_MODEL);
	marcar_ents[n][0] = Marcar_SpawnPart (ent, pos, team, kind, 0, sym);
	for (i = 1; i < MARCAR_PARTS; i++)
		marcar_ents[n][i] = Marcar_SpawnPart (ent, pos, team, kind, i, gi.modelindex (marcar_number_models[i - 1]));

	marcar_ents[n][0]->m_until = level.time + (kind == MARCAR_KIND_ENEMY ?
		Marcar_Value (marcar_tiempo_enemigo, 5, 0.1) : Marcar_Value (marcar_tiempo, 10, 0.1));
	marcar_ents[n][0]->think = Marcar_Think;
	marcar_ents[n][0]->nextthink = level.time + 0.2;

	Marcar_Sound (team, pos, gi.soundindex (kind == MARCAR_KIND_ENEMY ? MARCAR_ENEMY_SOUND : MARCAR_PLACE_SOUND));
}
