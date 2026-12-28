/*
===========================================================================
HZM coop - server-side demo recorder ("record everything") and instant replay.

A client demo only holds what the server sent that client: the entities in its PVS / area, the
sounds and effects near it. Anything out of view was never written, so the demo editor's free
camera finds an empty map there. This recorder sits on the server and writes, every server
frame, a snapshot that holds EVERY networked entity on the map - no PVS, no area, no farplane or
fov culling - plus every configstring change, the reliable server commands, all sounds and all
cgame effect messages.

It writes the standard client demo format (demos/<name>.dm_<protocol>: gamestate + snapshot
messages, each prefixed by sequence and length), so the stock client and its demo editor play it
back unchanged. It is not a client: it takes no slot in svs.clients, has no gentity, no team, no
scoreboard line, and the AI can never see it. It only reads server state - it never sets
SVF_SENT, lastNetTime or snapshotCounter, so the game behaves exactly as if it were not there.

TWO STREAMS share one frame of input (entities, commands, sounds, effects, prints):
  - the FILE stream: sv_record / F9 on a listen host / sv_autoRecord on dedicated servers
  - the REPLAY stream: a ring in memory on a listen server (sv_replay seconds, default 120).
    `sv_savereplay` (HOME, or the client's `savereplay`) writes the last sv_replay seconds to a
    demo. The ring gets a keyframe (a gamestate + a full snapshot) every SVR_KEY_MS, and drops
    everything before the newest keyframe that is older than the window; a saved replay starts
    at that keyframe and leaves out the later keyframe gamestates (the configstring commands in
    between already carry the state), so it plays as one continuous stretch.

EXTENSION BLOCK: after svc_EOF every message carries the OTHER players' playerStates (delta
coded per player, a full one every SVR_XPS_FULL frames). Any client stops reading at svc_EOF, so
old builds play the files unchanged; the demo editor reads it to watch any player first-person
(cl_parse.cpp CL_ParseDemoExtension, `demo_pov`).

INFO FILE: next to every demo it writes, demos/<name>.dmi - an info string the Film Room browser
reads (kind, maps, date, length, players, point of view).

The stored point of view is the listen-server host, else the first active player.

Commands (server owners only - players never need them):
  sv_record [name]     start (continuous across map changes)
  sv_stoprecord        stop
  sv_recordstatus      frames, cost, size
  sv_savereplay [name] save the instant replay
  sv_recordents [d]    entities d+ units from the point of view (for checking a recording)
Cvars:
  sv_autoRecord        1 = dedicated servers record every map automatically (2 = listen servers too)
  sv_autoRecordMax     keep at most this many auto demos (oldest deleted)
  sv_autoRecordMaxMB   ... and at most this many MB of them
  sv_replay            seconds of instant replay kept on a listen server (0 = off)
The client's `record` on a listen-server host (F9) is routed here - see CL_Record_f.
===========================================================================
*/

#include "server.h"
#include "../qcommon/bg_compat.h"
#include "../qcommon/hzm_diag.h"
#include "../qcommon/demo_animtab.h" // HZM coop [bug-10330]
#include <time.h>

#define SVR_MAX_PENDING		512
#define SVR_AUTO_PREFIX		"auto_"
#define SVR_KEY_MS			30000		// replay keyframe interval
#define SVR_XPS_FULL		40			// a full extra playerState every N frames per player
#define SVR_EXT_MAGIC		0x48		// 'H' - the extension block after svc_EOF
#define SVR_EXT_VERSION		1

enum { SVR_FILE, SVR_RING };

typedef struct {
	int		seq;
	int		len;
	int		time;		// svs.time
	int		skipGS;		// a replay keyframe gamestate: written only as the first message of a save
	char	map[64];	// gamestates: the map
	byte	*data;
} svrRingMsg_t;

typedef struct {
	int				kind;
	qboolean		active;

	// file
	qboolean		autoMode;		// started by sv_autoRecord: one file per map, rotated
	fileHandle_t	file;
	char			path[MAX_OSPATH];
	int				fileServerId;	// map the file was opened on: auto mode starts a new file per map

	// ring
	svrRingMsg_t	*ring;
	int				ringStart, ringCount, ringCap;
	int				ringBytes;
	int				lastKeyTime;

	int				serverId;		// map the current gamestate was written for (-1 = none yet)
	int				messageSequence;
	int				reliableSequence;

	// previous snapshot, for delta compression
	playerState_t	ps;
	entityState_t	*ents[2];
	int				numEnts[2];
	int				cur;
	qboolean		deltaValid;

	// the other players' playerStates (extension block)
	playerState_t	xps[MAX_CLIENTS];
	int				xage[MAX_CLIENTS];	// frames since the last full one, -1 = none sent yet

	// info
	int				startReal;		// Com_RealTime seconds
	int				playMs;			// game time covered
	char			maps[256];
	char			players[512];
	char			povName[MAX_NAME_LENGTH];

	// stats
	int				frames;
	int				maxEnts;
	unsigned long long	totalUsec;
	unsigned long long	maxUsec;
	int				bytes;
	int				maxMsg;
	int				gamestates;
} svrStream_t;

static svrStream_t	svf;	// the file
static svrStream_t	svp;	// the replay ring
static svrStream_t	*streams[2] = { &svf, &svp };

// shared per-frame input
static struct {
	int				povNum;			// stored point of view (client index), -1 = none
	int				lastTime;		// svs.time of the last frame written

	char			*pending;		// SVR_MAX_PENDING * MAX_STRING_CHARS
	int				numPending;
	int				droppedCmds;

	server_sound_t	sounds[MAX_SERVER_SOUNDS];
	int				numSounds;

	char			print[MAX_STRING_CHARS];
	qboolean		locprint;
	int				printX, printY;

	entityState_t	*frameEnts;		// this frame's entities, built once for both streams
	int				numFrameEnts;
} svr;

cvar_t	*sv_autoRecord;
cvar_t	*sv_autoRecordMax;
cvar_t	*sv_autoRecordMaxMB;
cvar_t	*sv_replay;

static void SVR_Close( svrStream_t *s );
static void SVR_AnimTab( const char *path ); // HZM coop [bug-10330]

/*
===============
SVR_IsRecording - any stream (the CGM slot and the sound hooks only collect while one runs)
===============
*/
qboolean SVR_IsRecording( void ) {
	return svf.active || svp.active;
}

int SVR_PovClient( void ) {
	return SVR_IsRecording() ? svr.povNum : -1;
}

static qboolean SVR_StreamReady( svrStream_t *s ) {
	return s->active && s->serverId == sv.serverId && ( s->kind == SVR_RING || s->file );
}

/*
===============
SVR_Ready

True once any stream has a gamestate for the running map - only then are commands, sounds and
effects collected (before it, the gamestate itself carries the state).
===============
*/
static qboolean SVR_Ready( void ) {
	return SVR_StreamReady( &svf ) || SVR_StreamReady( &svp );
}

static void SVR_Alloc( svrStream_t *s ) {
	if ( !svr.pending ) {
		svr.pending = (char *)Z_Malloc( SVR_MAX_PENDING * MAX_STRING_CHARS );
		svr.frameEnts = (entityState_t *)Z_Malloc( MAX_GENTITIES * sizeof( entityState_t ) );
	}
	if ( !s->ents[0] ) {
		s->ents[0] = (entityState_t *)Z_Malloc( MAX_GENTITIES * sizeof( entityState_t ) );
		s->ents[1] = (entityState_t *)Z_Malloc( MAX_GENTITIES * sizeof( entityState_t ) );
	}
}

/*
===============
Ring storage
===============
*/
static void SVR_RingFreeFirst( svrStream_t *s ) {
	svrRingMsg_t *m = &s->ring[s->ringStart];

	s->ringBytes -= m->len;
	Z_Free( m->data );
	m->data = NULL;
	s->ringStart++;
	s->ringCount--;
}

static void SVR_RingClear( svrStream_t *s ) {
	while ( s->ringCount > 0 ) {
		SVR_RingFreeFirst( s );
	}
	s->ringStart = 0;
}

static void SVR_RingPush( svrStream_t *s, msg_t *msg, qboolean skipGS, qboolean isGS ) {
	svrRingMsg_t	*m;

	if ( s->ringStart + s->ringCount >= s->ringCap ) {
		if ( s->ringStart > 0 ) {
			memmove( s->ring, s->ring + s->ringStart, s->ringCount * sizeof( svrRingMsg_t ) );
			s->ringStart = 0;
		}
		if ( s->ringCount >= s->ringCap ) {
			int				cap = s->ringCap ? s->ringCap * 2 : 4096;
			svrRingMsg_t	*n = (svrRingMsg_t *)Z_Malloc( cap * sizeof( svrRingMsg_t ) );

			if ( s->ring ) {
				Com_Memcpy( n, s->ring, s->ringCount * sizeof( svrRingMsg_t ) );
				Z_Free( s->ring );
			}
			s->ring = n;
			s->ringCap = cap;
		}
	}
	m = &s->ring[s->ringStart + s->ringCount++];
	m->seq = s->messageSequence;
	m->len = msg->cursize;
	m->time = svs.time;
	m->skipGS = skipGS;
	m->map[0] = 0;
	if ( isGS ) {
		Q_strncpyz( m->map, sv_mapname->string, sizeof( m->map ) );
	}
	m->data = (byte *)Z_Malloc( msg->cursize );
	Com_Memcpy( m->data, msg->data, msg->cursize );
	s->ringBytes += msg->cursize;
}

/*
===============
SVR_RingPrune

Keep everything from the newest gamestate (keyframe or level start) that is at least the window old.
===============
*/
static void SVR_RingPrune( svrStream_t *s ) {
	int		i, keep = -1, window = sv_replay->integer * 1000;

	for ( i = 0; i < s->ringCount; i++ ) {
		svrRingMsg_t *m = &s->ring[s->ringStart + i];

		if ( m->time > svs.time - window ) {
			break;
		}
		if ( m->map[0] ) {
			keep = i;
		}
	}
	while ( keep-- > 0 ) {
		SVR_RingFreeFirst( s );
	}
}

/*
===============
SVR_WriteMessage
===============
*/
static void SVR_WriteMessage( svrStream_t *s, msg_t *msg, qboolean isGS, qboolean skipGS ) {
	int		len;

	if ( s->kind == SVR_FILE ) {
		len = LittleLong( s->messageSequence );
		FS_Write( &len, 4, s->file );
		len = LittleLong( msg->cursize );
		FS_Write( &len, 4, s->file );
		FS_Write( msg->data, msg->cursize, s->file );
	} else {
		SVR_RingPush( s, msg, skipGS, isGS );
	}
	s->messageSequence++;
	s->bytes += msg->cursize + 8;
	if ( msg->cursize > s->maxMsg ) {
		s->maxMsg = msg->cursize;
	}
}

/*
===============
SVR_AddCommand
===============
*/
static void SVR_AddCommand( const char *cmd ) {
	if ( svr.numPending >= SVR_MAX_PENDING ) {
		svr.droppedCmds++;
		return;
	}
	Q_strncpyz( svr.pending + svr.numPending * MAX_STRING_CHARS, cmd, MAX_STRING_CHARS );
	svr.numPending++;
}

/*
===============
SVR_ServerCommand

Every reliable command added to a client. The stored point of view's commands are mirrored, so
the demo carries exactly what that player's own demo would (prints, chat, objectives, stufftext).
Configstrings come straight from SVR_Configstring instead, so they never depend on the POV.
===============
*/
void SVR_ServerCommand( client_t *client, const char *cmd ) {
	if ( !SVR_Ready() || client - svs.clients != svr.povNum ) {
		return;
	}
	if ( !strncmp( cmd, "cs ", 3 ) || !strncmp( cmd, "bcs", 3 ) ) {
		return;
	}
	SVR_AddCommand( cmd );
}

/*
===============
SVR_Configstring

Same command forms as SV_SendConfigstring.
===============
*/
void SVR_Configstring( int index ) {
	int		maxChunkSize = MAX_STRING_CHARS - 24;
	int		denormalized;
	size_t	len;
	char	buf[MAX_STRING_CHARS];
	char	cmd[MAX_STRING_CHARS];

	if ( !SVR_Ready() ) {
		return;
	}

	denormalized = (int)CPT_DenormalizeConfigstring( index );
	len = strlen( sv.configstrings[index] );

	if ( len >= (size_t)maxChunkSize ) {
		int		sent = 0;
		size_t	remaining = len;
		const char *op;

		while ( remaining > 0 ) {
			if ( sent == 0 ) {
				op = "bcs0";
			} else if ( remaining < (size_t)maxChunkSize ) {
				op = "bcs2";
			} else {
				op = "bcs1";
			}
			Q_strncpyz( buf, &sv.configstrings[index][sent], maxChunkSize );
			Com_sprintf( cmd, sizeof( cmd ), "%s %i \"%s\"\n", op, denormalized, buf );
			SVR_AddCommand( cmd );

			sent += ( maxChunkSize - 1 );
			if ( remaining > (size_t)( maxChunkSize - 1 ) ) {
				remaining -= ( maxChunkSize - 1 );
			} else {
				remaining = 0;
			}
		}
	} else {
		Com_sprintf( cmd, sizeof( cmd ), "cs %i \"%s\"\n", denormalized, sv.configstrings[index] );
		SVR_AddCommand( cmd );
	}
}

/*
===============
SVR_Sound / SVR_StopSound

Every sound the game plays, wherever it is on the map.
===============
*/
void SVR_Sound( vec3_t *org, int entnum, int channel, int sound_index, float volume, float mindist, float pitch, float maxdist, qboolean streamed ) {
	server_sound_t *s;

	if ( !SVR_Ready() || svr.numSounds >= MAX_SERVER_SOUNDS ) {
		return;
	}
	s = &svr.sounds[svr.numSounds++];
	Com_Memset( s, 0, sizeof( *s ) );
	s->entity_number = entnum;
	if ( org ) {
		VectorCopy( *org, s->origin );
	}
	s->channel = channel;
	s->volume = volume;
	s->min_dist = mindist;
	s->pitch = pitch;
	s->maxDist = maxdist;
	s->sound_index = sound_index;
	s->streamed = streamed;
}

void SVR_StopSound( int entnum, int channel ) {
	server_sound_t *s;

	if ( !SVR_Ready() || svr.numSounds >= MAX_SERVER_SOUNDS ) {
		return;
	}
	s = &svr.sounds[svr.numSounds++];
	Com_Memset( s, 0, sizeof( *s ) );
	s->stop_flag = qtrue;
	s->entity_number = entnum;
	s->channel = channel;
}

/*
===============
SVR_CenterPrint
===============
*/
void SVR_CenterPrint( int clientNum, const char *msg, qboolean locprint, int x, int y ) {
	if ( !SVR_Ready() || clientNum != svr.povNum ) {
		return;
	}
	Q_strncpyz( svr.print, msg, sizeof( svr.print ) );
	svr.locprint = locprint;
	svr.printX = x;
	svr.printY = y;
}

/*
===============
SVR_PickPov

The listen-server host (loopback), else the first active player.
===============
*/
static int SVR_PickPov( void ) {
	int			i;
	client_t	*cl;
	int			first = -1;

	for ( i = 0, cl = svs.clients; i < svs.iNumClients; i++, cl++ ) {
		if ( cl->state != CS_ACTIVE || !cl->gentity ) {
			continue;
		}
		if ( cl->netchan.remoteAddress.type == NA_LOOPBACK ) {
			return i;
		}
		if ( first < 0 ) {
			first = i;
		}
	}
	return first;
}

static qboolean SVR_HasLocalClient( void ) {
	int i;

	for ( i = 0; i < svs.iNumClients; i++ ) {
		if ( svs.clients[i].state == CS_ACTIVE && svs.clients[i].netchan.remoteAddress.type == NA_LOOPBACK ) {
			return qtrue;
		}
	}
	return qfalse;
}

/*
===============
Info (the .dmi next to each demo)
===============
*/
static void SVR_NoteMap( svrStream_t *s ) {
	const char *m = sv_mapname->string;
	const char *last = strrchr( s->maps, ' ' );

	last = last ? last + 1 : s->maps;
	if ( !Q_stricmp( last, m ) ) {
		return;
	}
	if ( s->maps[0] ) {
		Q_strcat( s->maps, sizeof( s->maps ), " " );
	}
	Q_strcat( s->maps, sizeof( s->maps ), m );
}

static void SVR_NotePlayers( svrStream_t *s ) {
	int		i;
	char	clean[MAX_NAME_LENGTH];

	for ( i = 0; i < svs.iNumClients; i++ ) {
		client_t *cl = &svs.clients[i];
		char	 *p;
		size_t	  n;

		if ( cl->state != CS_ACTIVE || !cl->name[0] ) {
			continue;
		}
		Q_strncpyz( clean, cl->name, sizeof( clean ) );
		Q_CleanStr( clean );
		for ( p = clean; *p; p++ ) {
			if ( *p == '\\' || *p == ';' || *p == '"' || *p == ',' ) {
				*p = '_';
			}
		}
		if ( !clean[0] ) {
			continue;
		}
		// already listed?
		n = strlen( clean );
		for ( p = s->players; ( p = strstr( p, clean ) ) != NULL; p += n ) {
			if ( ( p == s->players || p[-1] == ',' ) && ( p[n] == ',' || !p[n] ) ) {
				break;
			}
		}
		if ( p ) {
			continue;
		}
		if ( s->players[0] ) {
			Q_strcat( s->players, sizeof( s->players ), "," );
		}
		Q_strcat( s->players, sizeof( s->players ), clean );
		if ( i == svr.povNum && !s->povName[0] ) {
			Q_strncpyz( s->povName, clean, sizeof( s->povName ) );
		}
	}
}

void SVR_WriteInfo( const char *demoPath, const char *kind, const char *maps, int startReal, int playMs,
	const char *players, const char *pov ) {
	char	info[1024];
	char	path[MAX_OSPATH];
	char	*dot;
	qtime_t	t;
	time_t	tt = (time_t)startReal;
	struct tm *lt = localtime( &tt );

	(void)t;
	info[0] = 0;
	Info_SetValueForKey( info, "kind", kind );
	Info_SetValueForKey( info, "maps", maps );
	Info_SetValueForKey( info, "time", va( "%d", startReal ) );
	if ( lt ) {
		Info_SetValueForKey( info, "date", va( "%04d-%02d-%02d %02d:%02d", lt->tm_year + 1900, lt->tm_mon + 1,
			lt->tm_mday, lt->tm_hour, lt->tm_min ) );
	}
	Info_SetValueForKey( info, "length", va( "%d", playMs / 1000 ) );
	Info_SetValueForKey( info, "players", players );
	Info_SetValueForKey( info, "pov", pov );
	Info_SetValueForKey( info, "host", sv_hostname ? sv_hostname->string : "" );

	Q_strncpyz( path, demoPath, sizeof( path ) );
	dot = strrchr( path, '.' );
	if ( dot ) {
		*dot = 0;
	}
	Q_strcat( path, sizeof( path ), ".dmi" );
	FS_WriteFile( path, info, (int)strlen( info ) );
}

/*
===============
SVR_WriteGamestate

The same message SV_SendClientGameState builds, written for the stored point of view.
`skip` marks a replay keyframe gamestate (left out of a save after its first message).
===============
*/
static void SVR_WriteGamestate( svrStream_t *s, qboolean skip ) {
	static byte		buf[MAX_MSGLEN];
	msg_t			msg;
	int				i;
	entityState_t	nullstate;
	entityState_t	*base;

	MSG_Init( &msg, buf, sizeof( buf ) );
	MSG_WriteLong( &msg, 0 );		// reliable acknowledge

	MSG_WriteSVC( &msg, svc_gamestate );
	MSG_WriteLong( &msg, s->reliableSequence );

	for ( i = 0; i < MAX_CONFIGSTRINGS; i++ ) {
		if ( sv.configstrings[i][0] ) {
			MSG_WriteSVC( &msg, svc_configstring );
			MSG_WriteShort( &msg, (int)CPT_DenormalizeConfigstring( i ) );
			MSG_WriteScrambledBigString( &msg, sv.configstrings[i] );
		}
	}

	MSG_GetNullEntityState( &nullstate );
	for ( i = 0; i < MAX_GENTITIES; i++ ) {
		base = &sv.svEntities[i].baseline;
		if ( !base->number ) {
			continue;
		}
		MSG_WriteSVC( &msg, svc_baseline );
		MSG_WriteDeltaEntity( &msg, &nullstate, base, qtrue, sv.frameTime );
	}

	MSG_WriteByte( &msg, svc_EOF );
	MSG_WriteLong( &msg, svr.povNum );
	MSG_WriteLong( &msg, sv.checksumFeed );
	MSG_WriteServerFrameTime( &msg, sv.frameTime );
	MSG_WriteByte( &msg, svc_EOF );

	if ( msg.overflowed ) {
		Com_Printf( "^1sv_record: gamestate overflowed - recording stopped\n" );
		SVR_Close( s );
		s->active = qfalse;
		return;
	}

	SVR_WriteMessage( s, &msg, qtrue, skip );
	if ( s->kind == SVR_FILE && s->file ) {
		SVR_AnimTab( s->path ); // HZM coop [bug-10330] this map's tables, once per gamestate
	}

	if ( s->kind == SVR_FILE || !skip ) {
		Com_Printf( "^~^~^ SVREC gamestate stream=%s map=%s pov=%d\n", s->kind == SVR_FILE ? s->path : "replay",
			sv_mapname->string, svr.povNum );
	}
	s->serverId = sv.serverId;
	s->deltaValid = qfalse;
	s->lastKeyTime = svs.time;
	for ( i = 0; i < MAX_CLIENTS; i++ ) {
		s->xage[i] = -1;
	}
	if ( !skip ) {
		s->gamestates++;
	}
	SVR_NoteMap( s );
	SVR_NotePlayers( s );
}

/*
===============
SVR_IsSkyEntity

The engine marks entities it reached through the sky portal pass with RF_SKYENTITY. Without a
viewpoint there is no such pass, so: an entity is in the sky box when its area is the sky
origin's (the sky box is sealed off from the playable map).
===============
*/
static qboolean SVR_IsSkyEntity( svEntity_t *svEnt, int skyArea ) {
	if ( skyArea < 0 ) {
		return qfalse;
	}
	return svEnt->areanum == skyArea || svEnt->areanum2 == skyArea;
}

/*
===============
SVR_BuildEntities

Every entity a client could ever be sent, from anywhere: the PVS / area / farplane / visibility
tests of SV_AddEntitiesVisibleFromPoint are skipped, the per-client and "nothing to draw" ones kept.
===============
*/
static int SVR_BuildEntities( entityState_t *out ) {
	int			e, n = 0;
	gentity_t	*ent, *parentEnt;
	svEntity_t	*svEnt;
	int			skyArea = -1;

	if ( sv.skyportal ) {
		for ( e = 0; e < sv.num_entities; e++ ) {
			ent = SV_GentityNum( e );
			if ( ent->inuse && ent->r.linked && ( ent->s.renderfx & RF_SKYORIGIN ) ) {
				skyArea = CM_LeafArea( CM_PointLeafnum( ent->s.origin ) );
				break;
			}
		}
	}

	for ( e = 0; e < sv.num_entities && n < MAX_GENTITIES; e++ ) {
		ent = SV_GentityNum( e );

		if ( !ent->inuse || !ent->r.linked ) {
			continue;
		}
		if ( ent->r.svFlags & SVF_NOCLIENT ) {
			continue;
		}
		if ( ( ent->r.svFlags & SVF_SINGLECLIENT ) && ent->r.singleClient != svr.povNum ) {
			continue;
		}
		if ( ( ent->r.svFlags & SVF_NOTSINGLECLIENT ) && ent->r.singleClient == svr.povNum ) {
			continue;
		}

		parentEnt = NULL;
		if ( ent->s.parent != ENTITYNUM_NONE ) {
			parentEnt = SV_GentityNum( ent->s.parent );
			if ( parentEnt && ( parentEnt->r.svFlags & SVF_NOCLIENT ) ) {
				continue;
			}
		}

		if ( !( ent->s.renderfx & RF_SKYORIGIN )
			&& !( ent->r.svFlags & ( SVF_BROADCAST | SVF_SENDONCE | SVF_SENDPVS ) )
			&& !parentEnt && !ent->s.modelindex && !ent->s.loopSound ) {
			continue;	// nothing to draw or hear
		}

		svEnt = SV_SvEntityForGentity( parentEnt ? parentEnt : ent );

		out[n] = ent->s;
		// these are per-viewer marks the snapshot builder leaves on the shared state
		out[n].renderfx &= ~( RF_SHADOW_PLANE | RF_WRAP_FRAMES | RF_SKYENTITY );
		if ( !( ent->s.renderfx & RF_SKYORIGIN ) && SVR_IsSkyEntity( svEnt, skyArea ) ) {
			out[n].renderfx |= RF_SKYENTITY;
		}
		n++;
	}
	return n;	// entity numbers ascend, as delta compression needs
}

/*
===============
SVR_EmitEntities

SV_EmitPacketEntities over a stream's own two frames.
===============
*/
static void SVR_EmitEntities( entityState_t *from, int numFrom, entityState_t *to, int numTo, msg_t *msg ) {
	int		oldindex = 0, newindex = 0;
	int		oldnum, newnum;

	while ( newindex < numTo || oldindex < numFrom ) {
		newnum = newindex >= numTo ? 99999 : to[newindex].number;
		oldnum = oldindex >= numFrom ? 99999 : from[oldindex].number;

		if ( newnum == oldnum ) {
			MSG_WriteDeltaEntity( msg, &from[oldindex], &to[newindex], qfalse, sv.frameTime );
			oldindex++;
			newindex++;
		} else if ( newnum < oldnum ) {
			MSG_WriteDeltaEntity( msg, &sv.svEntities[newnum].baseline, &to[newindex], qtrue, sv.frameTime );
			newindex++;
		} else {
			MSG_WriteDeltaEntity( msg, &from[oldindex], NULL, qtrue, sv.frameTime );
			oldindex++;
		}
	}
	MSG_WriteEntityNum( msg, MAX_GENTITIES - 1 );
}

static void SVR_ClientPs( int clientNum, playerState_t *out ) {
	playerState_t *gps = SV_GameClientNum( clientNum );

	*out = *gps;
	out->net_pm_flags = CPT_DenormalizePlayerStateFlags( gps->pm_flags );
	out->iNetViewModelAnim = CPT_DenormalizeViewModelAnim( gps->iViewModelAnim );
	out->radarInfo = clientNum < svs.iNumClients ? svs.clients[clientNum].radarInfo : 0; // [v1.10.62] a bot has no server client
}

/*
HZM coop [v1.10.62] a bot (addbot) is a game-side client in a slot past sv_maxclients (sv_maxbots of them): it has no
svs.clients entry, so the extension block left it out and a demo could not watch it (corner view, split screen).
*/
static qboolean SVR_BotActive( int i ) {
	gentity_t *g;
	if ( i < svs.iNumClients || i >= MAX_CLIENTS || i >= svs.iNumClients + Cvar_VariableIntegerValue( "sv_maxbots" ) ) {
		return qfalse;
	}
	g = SV_GentityNum( i );
	return ( g && ( g->r.svFlags & ( 1 << 1 ) ) ) ? qtrue : qfalse; // SVF_BOT (fgame/g_public.h)
}

/*
===============
SVR_WriteExtension

After svc_EOF: every other player's playerState, so the demo editor can watch any of them first-person.
  byte magic, byte version, byte count, then per player: byte client, bit full, delta playerState
===============
*/
static void SVR_WriteExtension( svrStream_t *s, msg_t *msg ) {
	int			i, n = 0;
	int			list[MAX_CLIENTS];
	playerState_t ps;

	for ( i = 0; i < svs.iNumClients && i < MAX_CLIENTS; i++ ) {
		if ( i == svr.povNum || svs.clients[i].state != CS_ACTIVE || !svs.clients[i].gentity ) {
			s->xage[i] = -1;
			continue;
		}
		list[n++] = i;
	}
	for ( ; i < MAX_CLIENTS; i++ ) { // [v1.10.62] the bots
		if ( i == svr.povNum || !SVR_BotActive( i ) ) {
			s->xage[i] = -1;
			continue;
		}
		list[n++] = i;
	}
	MSG_WriteByte( msg, SVR_EXT_MAGIC );
	MSG_WriteByte( msg, SVR_EXT_VERSION );
	MSG_WriteByte( msg, n );
	for ( i = 0; i < n; i++ ) {
		int			c = list[i];
		qboolean	full = s->xage[c] < 0 || s->xage[c] >= SVR_XPS_FULL;

		SVR_ClientPs( c, &ps );
		MSG_WriteByte( msg, c );
		MSG_WriteBits( msg, full ? 1 : 0, 1 );
		MSG_WriteDeltaPlayerstate( msg, full ? NULL : &s->xps[c], &ps, sv.frameTime );
		s->xps[c] = ps;
		s->xage[c] = full ? 1 : s->xage[c] + 1;
	}
}

/*
===============
SVR_WriteSnapshot - one stream's message for this frame (entities already built into svr.frameEnts)
===============
*/
static void SVR_WriteSnapshot( svrStream_t *s, playerState_t *ps ) {
	static byte		buf[MAX_MSGLEN];
	msg_t			msg;
	int				i, next, areabytes;
	byte			areabits[MAX_MAP_AREA_BYTES];

	next = s->cur ^ 1;
	Com_Memcpy( s->ents[next], svr.frameEnts, svr.numFrameEnts * sizeof( entityState_t ) );
	s->numEnts[next] = svr.numFrameEnts;
	if ( svr.numFrameEnts > s->maxEnts ) {
		s->maxEnts = svr.numFrameEnts;
	}

	MSG_Init( &msg, buf, sizeof( buf ) );
	MSG_WriteLong( &msg, 0 );		// reliable acknowledge

	// reliable commands, numbered on from the gamestate's sequence
	for ( i = 0; i < svr.numPending; i++ ) {
		s->reliableSequence++;
		MSG_WriteSVC( &msg, svc_serverCommand );
		MSG_WriteLong( &msg, s->reliableSequence );
		MSG_WriteScrambledString( &msg, svr.pending + i * MAX_STRING_CHARS );
	}

	MSG_WriteSVC( &msg, svc_snapshot );
	MSG_WriteLong( &msg, svs.time );
	MSG_WriteByte( &msg, sv.timeResidual > 254 ? 255 : sv.timeResidual );
	MSG_WriteByte( &msg, s->deltaValid ? 1 : 0 );	// delta from the previous message
	MSG_WriteByte( &msg, svs.snapFlagServerBit );

	// every area visible: an all-zero mask (the mask marks areas that are NOT seen)
	areabytes = CM_WriteAreaBits( areabits, 0 );
	if ( areabytes > 255 ) {
		areabytes = 0;
	}
	Com_Memset( areabits, 0, sizeof( areabits ) );
	MSG_WriteByte( &msg, areabytes );
	MSG_WriteData( &msg, areabits, areabytes );

	if ( s->deltaValid ) {
		MSG_WriteDeltaPlayerstate( &msg, &s->ps, ps, sv.frameTime );
		SVR_EmitEntities( s->ents[s->cur], s->numEnts[s->cur], s->ents[next], s->numEnts[next], &msg );
	} else {
		MSG_WriteDeltaPlayerstate( &msg, NULL, ps, sv.frameTime );
		SVR_EmitEntities( NULL, 0, s->ents[next], s->numEnts[next], &msg );
	}

	MSG_WriteSounds( &msg, svr.sounds, svr.numSounds );

	if ( svr.print[0] ) {
		if ( svr.locprint ) {
			MSG_WriteSVC( &msg, svc_locprint );
			MSG_WriteShort( &msg, svr.printX );
			MSG_WriteShort( &msg, svr.printY );
			MSG_WriteScrambledString( &msg, svr.print );
		} else {
			MSG_WriteSVC( &msg, svc_centerprint );
			MSG_WriteScrambledString( &msg, svr.print );
		}
	}

	SV_CopyCGMSlot( SVR_CGM_SLOT, &msg );

	MSG_WriteByte( &msg, svc_EOF );
	SVR_WriteExtension( s, &msg );

	if ( msg.overflowed ) {
		// cannot happen with MAX_MSGLEN at 256 KB; if it ever does, resync with a full snapshot
		Com_Printf( "^3sv_record: snapshot overflowed - skipped\n" );
		s->deltaValid = qfalse;
		return;
	}

	SVR_WriteMessage( s, &msg, qfalse, qfalse );
	s->ps = *ps;
	s->cur = next;
	s->deltaValid = qtrue;
	s->frames++;
}

/*
===============
SVR_Rotate

Keep the auto demos under sv_autoRecordMax files and sv_autoRecordMaxMB megabytes: oldest go first.
Names start with the date, so name order is age order. The .dmi, the .jpg and the card's small picture go with it.
===============
*/
static int QDECL SVR_StrCmp( const void *a, const void *b ) {
	return strcmp( *(const char **)a, *(const char **)b );
}

// HZM coop [bug-10330] the anim names behind the numbers a server demo stores (demos/<name>.animtab)
static const char *SVR_AT_CS( int index ) {
	return sv.configstrings[index];
}

static void SVR_AnimTab( const char *path ) {
	DemoAnimTab_Update( path, sv_mapname->string, SVR_AT_CS, CS_MODELS, MAX_MODELS );
}

static void SVR_RemoveDemo( const char *path ) {
	char	base[MAX_OSPATH];
	char	*dot;

	FS_HomeRemove( path );
	Q_strncpyz( base, path, sizeof( base ) );
	dot = strrchr( base, '.' );
	if ( dot ) {
		*dot = 0;
	}
	FS_HomeRemove( va( "%s.dmi", base ) );
	FS_HomeRemove( va( "%s.jpg", base ) );
	FS_HomeRemove( va( "demos/thumbs/%s.jpg", COM_SkipPath( base ) ) ); // HZM coop [bug-14585] the Film Room's card picture
	DemoAnimTab_Remove( path ); // HZM coop [bug-10330]
}

static void SVR_Rotate( void ) {
	char	**list;
	char	*names[1024];
	int		num, n = 0, i;
	char	ext[16];
	char	path[MAX_OSPATH];
	// HZM coop [bug-11443] 64-bit: `long` is 32-bit on Windows, so 2048 MB (the default) overflowed to a negative cap
	// (= no size cap at all), 4096 to 0, and 5000 to ~904 MB; a folder over 2 GB also overflowed the running total
	long long	total = 0;
	int		maxFiles = sv_autoRecordMax->integer;
	long long	maxBytes = (long long)sv_autoRecordMaxMB->integer * 1024 * 1024;

	Com_sprintf( ext, sizeof( ext ), ".dm_%d", com_protocol->integer );
	list = FS_ListFiles( "demos", ext, qfalse, &num );
	for ( i = 0; i < num && n < 1024; i++ ) {
		long sz;

		if ( Q_stricmpn( list[i], SVR_AUTO_PREFIX, strlen( SVR_AUTO_PREFIX ) ) ) {
			continue;
		}
		Com_sprintf( path, sizeof( path ), "demos/%s", list[i] );
		if ( !Q_stricmp( path, svf.path ) ) {
			continue;	// the one being written
		}
		names[n++] = list[i];
		sz = FS_ReadFileEx( path, NULL, qtrue );
		total += sz > 0 ? sz : 0;
	}
	qsort( names, n, sizeof( names[0] ), SVR_StrCmp );
	for ( i = 0; i < n; i++ ) {
		long sz;

		// the file being written counts as one of the kept ones
		if ( ( maxFiles <= 0 || n - i + 1 <= maxFiles ) && ( maxBytes <= 0 || total <= maxBytes ) ) {
			break;
		}
		Com_sprintf( path, sizeof( path ), "demos/%s", names[i] );
		sz = FS_ReadFileEx( path, NULL, qtrue );
		SVR_RemoveDemo( path );
		Com_Printf( "sv_record: rotated out %s\n", path );
		total -= sz > 0 ? sz : 0;
	}
	FS_FreeFileList( list );
}

static void SVR_ResetStream( svrStream_t *s ) {
	qtime_t t;

	s->serverId = -1;
	s->messageSequence = 1;
	s->reliableSequence = 0;
	s->deltaValid = qfalse;
	s->frames = 0;
	s->maxEnts = 0;
	s->totalUsec = 0;
	s->maxUsec = 0;
	s->bytes = 0;
	s->maxMsg = 0;
	s->gamestates = 0;
	s->playMs = 0;
	s->maps[0] = 0;
	s->players[0] = 0;
	s->povName[0] = 0;
	s->startReal = Com_RealTime( &t );
}

/*
===============
SVR_Open
===============
*/
static qboolean SVR_Open( const char *name ) {
	Com_sprintf( svf.path, sizeof( svf.path ), "demos/%s.dm_%d", name, com_protocol->integer );
	svf.file = FS_FOpenFileWrite( svf.path );
	if ( !svf.file ) {
		Com_Printf( "^1sv_record: couldn't open %s\n", svf.path );
		svf.path[0] = 0;
		return qfalse;
	}
	Com_Printf( "^2sv_record: recording everything on the map to %s\n", svf.path );
	SVR_ResetStream( &svf );
	svf.fileServerId = sv.serverId;
	svr.droppedCmds = 0;
	return qtrue;
}

/*
===============
SVR_Close
===============
*/
static void SVR_Close( svrStream_t *s ) {
	int		len = -1;

	if ( s->kind == SVR_RING ) {
		SVR_RingClear( s );
		s->serverId = -1;
		return;
	}
	if ( s->file ) {
		FS_Write( &len, 4, s->file );
		FS_Write( &len, 4, s->file );
		FS_FCloseFile( s->file );
		s->file = 0;
		if ( s->gamestates ) {
			SVR_AnimTab( s->path ); // HZM coop [bug-10330] models the map loaded after its gamestate
		}
		if ( !s->gamestates ) {
			SVR_RemoveDemo( s->path );
			Com_Printf( "sv_record: nobody entered the map - removed the empty %s\n", s->path );
			s->serverId = -1;
			return;
		}
		SVR_WriteInfo( s->path, s->autoMode ? "auto" : "full", s->maps, s->startReal, s->playMs, s->players,
			s->povName );
		Com_Printf( "sv_record: stopped %s - %d snapshots, %d map(s), %.1f MB, avg %.3f ms max %.3f ms per frame, peak %d entities\n",
			s->path, s->frames, s->gamestates, s->bytes / ( 1024.0 * 1024.0 ),
			s->frames ? ( s->totalUsec / (double)s->frames ) / 1000.0 : 0.0,
			s->maxUsec / 1000.0, s->maxEnts );
		Com_Printf( "^~^~^ SVREC stop file=%s frames=%d maps=%d bytes=%d avg_us=%d max_us=%d peak_ents=%d max_msg=%d dropped_cmds=%d\n",
			s->path, s->frames, s->gamestates, s->bytes,
			s->frames ? (int)( s->totalUsec / s->frames ) : 0, (int)s->maxUsec, s->maxEnts, s->maxMsg, svr.droppedCmds );
	}
	s->serverId = -1;
}

static void SVR_AutoName( const char *prefix, char *out, int size ) {
	qtime_t	t;
	char	map[MAX_QPATH];
	char	*s;

	Com_RealTime( &t );
	Q_strncpyz( map, sv_mapname->string, sizeof( map ) );
	for ( s = map; *s; s++ ) {
		if ( *s == '/' || *s == '\\' || *s == ':' || *s == '$' ) {
			*s = '_';
		}
	}
	Com_sprintf( out, size, "%s%04d-%02d-%02d_%02d-%02d-%02d_%s", prefix,
		t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, map );
}

/*
===============
SVR_Start
===============
*/
static qboolean SVR_Start( const char *name, qboolean autoMode ) {
	if ( svf.active ) {
		SVR_Close( &svf );
		svf.active = qfalse;
	}
	SVR_Alloc( &svf );
	if ( !SVR_Open( name ) ) {
		return qfalse;
	}
	svf.active = qtrue;
	svf.autoMode = autoMode;
	if ( !svp.active ) {
		svr.povNum = -1;
		svr.numPending = 0;
		svr.numSounds = 0;
		svr.print[0] = 0;
	}
	if ( autoMode ) {
		SVR_Rotate();
	}
	return qtrue;
}

/*
===============
SVR_Stop
===============
*/
void SVR_Stop( void ) {
	if ( !svf.active ) {
		return;
	}
	SVR_Close( &svf );
	svf.active = qfalse;
	if ( !svp.active ) {
		svr.povNum = -1;
		SV_ResetCGMSlot( SVR_CGM_SLOT );
	}
}

/*
===============
SVR_ReplayUpdate - start / stop the ring with sv_replay and the local player
===============
*/
static void SVR_ReplayUpdate( void ) {
	qboolean want = sv_replay->integer > 0 && !com_dedicated->integer && SVR_HasLocalClient();

	if ( want && !svp.active ) {
		SVR_Alloc( &svp );
		SVR_ResetStream( &svp );
		svp.active = qtrue;
		if ( !svf.active ) {
			svr.povNum = -1;
			svr.numPending = 0;
			svr.numSounds = 0;
			svr.print[0] = 0;
		}
	} else if ( !want && svp.active ) {
		SVR_Close( &svp );
		svp.active = qfalse;
		if ( !svf.active ) {
			svr.povNum = -1;
			SV_ResetCGMSlot( SVR_CGM_SLOT );
		}
	}
}

/*
===============
SVR_Frame

After SV_SendClientMessages, once per server frame that ran the game.
===============
*/
void SVR_Frame( void ) {
	unsigned long long	t0, dt;
	int					pov, i, gap;
	qboolean			newPov;
	playerState_t		ps;

	if ( sv.state != SS_GAME ) {
		return;
	}

	// dedicated servers record every map on their own
	if ( !svf.active && sv_autoRecord->integer
		&& ( com_dedicated->integer || sv_autoRecord->integer >= 2 )
		&& SVR_PickPov() >= 0 ) {
		char name[MAX_QPATH];

		SVR_AutoName( SVR_AUTO_PREFIX, name, sizeof( name ) );
		SVR_Start( name, qtrue );
	}
	SVR_ReplayUpdate();

	if ( !SVR_IsRecording() ) {
		return;
	}
	if ( svs.time == svr.lastTime && SVR_Ready() ) {
		return;		// no game frame ran
	}

	t0 = HzmDiag_Micros();

	// a new map: auto mode starts a new file, a manual recording carries on in the same file
	if ( svf.active && svf.autoMode && svf.fileServerId != sv.serverId ) {
		char name[MAX_QPATH];

		SVR_Close( &svf );
		SVR_AutoName( SVR_AUTO_PREFIX, name, sizeof( name ) );
		if ( !SVR_Open( name ) ) {
			svf.active = qfalse;
		} else {
			SVR_Rotate();
		}
	}

	pov = svr.povNum;
	if ( pov < 0 || pov >= svs.iNumClients || svs.clients[pov].state != CS_ACTIVE || !svs.clients[pov].gentity ) {
		pov = SVR_PickPov();
		if ( pov < 0 ) {
			return;		// nobody in the game yet: nothing to frame the snapshot on
		}
	}
	newPov = pov != svr.povNum;
	svr.povNum = pov;

	if ( !g_CGMessagesReady( SVR_CGM_SLOT ) ) {
		SV_InitCGMessage( SVR_CGM_SLOT );
	}

	svr.numFrameEnts = SVR_BuildEntities( svr.frameEnts );
	SVR_ClientPs( pov, &ps );
	gap = svs.time - svr.lastTime;

	for ( i = 0; i < 2; i++ ) {
		svrStream_t *s = streams[i];

		if ( !s->active || ( s->kind == SVR_FILE && !s->file ) ) {
			continue;
		}
		// a new point of view needs a gamestate naming it (clientNum is in the gamestate)
		if ( newPov || s->serverId != sv.serverId ) {
			SVR_WriteGamestate( s, qfalse );
		} else if ( s->kind == SVR_RING && svs.time - s->lastKeyTime >= SVR_KEY_MS ) {
			SVR_WriteGamestate( s, qtrue );		// replay keyframe
		}
		if ( !s->active ) {
			continue;
		}
		if ( s->deltaValid && gap > 0 && gap < 1000 ) {
			s->playMs += gap;
		}
		SVR_WriteSnapshot( s, &ps );
		if ( s->kind == SVR_RING ) {
			SVR_RingPrune( s );
			if ( ( s->frames % 200 ) == 0 ) {
				SVR_NotePlayers( s );
			}
		} else if ( ( s->frames % 200 ) == 0 ) {
			SVR_NotePlayers( s );
		}
	}

	// this frame's input went to every stream
	svr.numPending = 0;
	svr.numSounds = 0;
	svr.print[0] = 0;
	SV_ResetCGMSlot( SVR_CGM_SLOT );
	svr.lastTime = svs.time;

	dt = HzmDiag_Micros() - t0;
	for ( i = 0; i < 2; i++ ) {
		if ( streams[i]->active ) {
			streams[i]->totalUsec += dt;
			if ( dt > streams[i]->maxUsec ) {
				streams[i]->maxUsec = dt;
			}
		}
	}
}

/*
===============
SVR_SaveReplay

Writes the ring as a demo: from its first message (always a gamestate), leaving out the later
keyframe gamestates. Returns the path written, or NULL.
===============
*/
static const char *SVR_SaveReplay( const char *name ) {
	static char		path[MAX_OSPATH];
	fileHandle_t	f;
	int				i, len, first, last, msgs = 0, playMs = 0, prevTime = 0;
	char			maps[256];
	qtime_t			t;

	if ( !svp.active || svp.ringCount <= 0 ) {
		Com_Printf( "sv_savereplay: no replay yet (sv_replay %d)\n", sv_replay->integer );
		return NULL;
	}
	Com_sprintf( path, sizeof( path ), "demos/%s.dm_%d", name, com_protocol->integer );
	f = FS_FOpenFileWrite( path );
	if ( !f ) {
		Com_Printf( "^1sv_savereplay: couldn't open %s\n", path );
		return NULL;
	}
	first = svp.ringStart;
	last = svp.ringStart + svp.ringCount;
	maps[0] = 0;
	for ( i = first; i < last; i++ ) {
		svrRingMsg_t *m = &svp.ring[i];

		if ( m->skipGS && i != first ) {
			continue;
		}
		if ( m->map[0] && ( !maps[0] || Q_stricmp( strrchr( maps, ' ' ) ? strrchr( maps, ' ' ) + 1 : maps, m->map ) ) ) {
			if ( maps[0] ) {
				Q_strcat( maps, sizeof( maps ), " " );
			}
			Q_strcat( maps, sizeof( maps ), m->map );
		}
		if ( prevTime && !m->map[0] && m->time - prevTime > 0 && m->time - prevTime < 1000 ) {
			playMs += m->time - prevTime;
		}
		if ( !m->map[0] ) {
			prevTime = m->time;
		}
		len = LittleLong( m->seq );
		FS_Write( &len, 4, f );
		len = LittleLong( m->len );
		FS_Write( &len, 4, f );
		FS_Write( m->data, m->len, f );
		msgs++;
	}
	len = -1;
	FS_Write( &len, 4, f );
	FS_Write( &len, 4, f );
	FS_FCloseFile( f );
	SVR_AnimTab( path ); // HZM coop [bug-10330]
	SVR_NotePlayers( &svp );
	SVR_WriteInfo( path, "replay", maps, Com_RealTime( &t ) - playMs / 1000, playMs, svp.players, svp.povName );
	Com_Printf( "^~^~^ SVREC replay file=%s msgs=%d seconds=%d ring_kb=%d\n", path, msgs, playMs / 1000,
		svp.ringBytes / 1024 );
	return path;
}

/*
===============
SVR_Shutdown

Server going down (quit, disconnect, error): finish the file so it plays.
===============
*/
void SVR_Shutdown( void ) {
	SVR_Stop();
	if ( svp.active ) {
		SVR_Close( &svp );
		svp.active = qfalse;
	}
	svr.povNum = -1;
}

/*
===============
Commands
===============
*/
static void SVR_Record_f( void ) {
	char name[MAX_QPATH];

	if ( !com_sv_running->integer || sv.state != SS_GAME ) {
		Com_Printf( "sv_record: no map running\n" );
		return;
	}
	if ( Cmd_Argc() > 1 ) {
		char	want[MAX_QPATH];
		int		n;

		// HZM coop [bug-10540] never overwrite an older recording: <name>_2, _3 ...
		Q_strncpyz( want, Cmd_Argv( 1 ), sizeof( want ) );
		Q_strncpyz( name, want, sizeof( name ) );
		for ( n = 2; n < 1000 && FS_FileExists( va( "demos/%s.dm_%d", name, com_protocol->integer ) ); n++ ) {
			Com_sprintf( name, sizeof( name ), "%s_%d", want, n );
		}
	} else {
		SVR_AutoName( "server_", name, sizeof( name ) );
	}
	SVR_Start( name, qfalse );
}

static void SVR_StopRecord_f( void ) {
	if ( !svf.active ) {
		Com_Printf( "sv_record: not recording\n" );
		return;
	}
	SVR_Stop();
}

static void SVR_SaveReplay_f( void ) {
	char		name[MAX_QPATH];
	const char	*p;

	if ( !com_sv_running->integer || sv.state != SS_GAME ) {
		Com_Printf( "sv_savereplay: no map running\n" );
		return;
	}
	if ( Cmd_Argc() > 1 ) {
		Q_strncpyz( name, Cmd_Argv( 1 ), sizeof( name ) );
	} else {
		SVR_AutoName( "replay_", name, sizeof( name ) );
	}
	p = SVR_SaveReplay( name );
	if ( p ) {
		Com_Printf( "^2[REPLAY] saved the last %d seconds -> %s\n", sv_replay->integer, p );
	}
}

static void SVR_Status_f( void ) {
	if ( svp.active ) {
		Com_Printf( "sv_replay: %d s ring, %d messages, %d KB, avg %.3f ms per frame\n", sv_replay->integer,
			svp.ringCount, svp.ringBytes / 1024, svp.frames ? ( svp.totalUsec / (double)svp.frames ) / 1000.0 : 0.0 );
		Com_Printf( "^~^~^ SVREC ring msgs=%d kb=%d frames=%d avg_us=%d max_us=%d\n", svp.ringCount,
			svp.ringBytes / 1024, svp.frames, svp.frames ? (int)( svp.totalUsec / svp.frames ) : 0, (int)svp.maxUsec );
	}
	if ( !svf.active ) {
		Com_Printf( "sv_record: not recording (sv_autoRecord %d)\n", sv_autoRecord->integer );
		return;
	}
	Com_Printf( "sv_record: %s%s - %d snapshots, %.1f MB, avg %.3f ms max %.3f ms, peak %d entities, pov client %d\n",
		svf.path, svf.autoMode ? " (auto)" : "", svf.frames, svf.bytes / ( 1024.0 * 1024.0 ),
		svf.frames ? ( svf.totalUsec / (double)svf.frames ) / 1000.0 : 0.0, svf.maxUsec / 1000.0,
		svf.maxEnts, svr.povNum );
	Com_Printf( "^~^~^ SVREC status file=%s frames=%d bytes=%d avg_us=%d max_us=%d peak_ents=%d max_msg=%d pov=%d\n",
		svf.path, svf.frames, svf.bytes, svf.frames ? (int)( svf.totalUsec / svf.frames ) : 0,
		(int)svf.maxUsec, svf.maxEnts, svf.maxMsg, svr.povNum );
}

/*
===============
SVR_Ents_f

sv_recordents [mindist] - what the recorder holds that the point of view's own demo would not: every
drawn entity at least mindist (default 1500) from it, with its model. For checking a recording.
===============
*/
static void SVR_Ents_f( void ) {
	int			e, n = 0, pov;
	float		minDist = Cmd_Argc() > 1 ? atof( Cmd_Argv( 1 ) ) : 1500.0f;
	gentity_t	*ent, *pe;
	vec3_t		d;
	const char	*model;

	if ( sv.state != SS_GAME ) {
		return;
	}
	pov = svr.povNum >= 0 ? svr.povNum : SVR_PickPov();
	if ( pov < 0 ) {
		Com_Printf( "sv_recordents: nobody in the game\n" );
		return;
	}
	pe = svs.clients[pov].gentity;
	for ( e = 0; e < sv.num_entities; e++ ) {
		ent = SV_GentityNum( e );
		if ( !ent->inuse || !ent->r.linked || ( ent->r.svFlags & SVF_NOCLIENT ) || !ent->s.modelindex ) {
			continue;
		}
		VectorSubtract( ent->s.origin, pe->s.origin, d );
		if ( VectorLength( d ) < minDist ) {
			continue;
		}
		model = sv.configstrings[CS_MODELS + ent->s.modelindex];
		Com_Printf( "^~^~^ SVRENT num=%d type=%d dist=%.0f org=%.0f %.0f %.0f model=%s\n", e, ent->s.eType,
			VectorLength( d ), ent->s.origin[0], ent->s.origin[1], ent->s.origin[2], model ? model : "" );
		n++;
	}
	Com_Printf( "sv_recordents: %d entities %.0f+ units from client %d\n", n, minDist, pov );
}

void SVR_Init( void ) {
	svf.kind = SVR_FILE;
	svp.kind = SVR_RING;
	sv_autoRecord = Cvar_Get( "sv_autoRecord", "1", CVAR_ARCHIVE );
	sv_autoRecordMax = Cvar_Get( "sv_autoRecordMax", "30", CVAR_ARCHIVE );
	sv_autoRecordMaxMB = Cvar_Get( "sv_autoRecordMaxMB", "2048", CVAR_ARCHIVE );
	sv_replay = Cvar_Get( "sv_replay", "120", CVAR_ARCHIVE );
	Cmd_AddCommand( "sv_record", SVR_Record_f );
	Cmd_AddCommand( "sv_stoprecord", SVR_StopRecord_f );
	Cmd_AddCommand( "sv_recordstatus", SVR_Status_f );
	Cmd_AddCommand( "sv_savereplay", SVR_SaveReplay_f );
	Cmd_AddCommand( "sv_recordents", SVR_Ents_f );
	SVR_InitDownloads();
	svf.serverId = -1;
	svp.serverId = -1;
	svr.povNum = -1;
}

/*
===============
Demo downloads (the Film Room's "get this server's last match")

A client asks for "<gamedir>/demos/<name>.<dm_N|dmi|jpg>" over the stock in-game download channel
(sv_client.c SV_WriteDownloadToClient). <name> "@last" is this server's newest FINISHED demo (never
the one being written). Only files straight inside demos/ with those three extensions; nothing else
the download channel could reach is opened up. sv_allowDemoDownload 0 turns it off.
===============
*/
cvar_t *sv_allowDemoDownload;

static int QDECL SVR_StrCmpRev( const void *a, const void *b ) {
	return strcmp( *(const char **)b, *(const char **)a );
}

/*
SVR_ResolveDemoDownload - rewrites "@last" in place; returns qtrue when the name is a demo download
this server allows.
*/
qboolean SVR_ResolveDemoDownload( char *name, int size ) {
	char		prefix[MAX_QPATH], base[MAX_QPATH], ext[16];
	const char	*file, *dot;
	const char	*p;

	if ( !sv_allowDemoDownload || !sv_allowDemoDownload->integer ) {
		return qfalse;
	}
	Com_sprintf( prefix, sizeof( prefix ), "%s/demos/", FS_GetCurrentGameDir() );
	if ( Q_stricmpn( name, prefix, (int)strlen( prefix ) ) ) {
		return qfalse;
	}
	file = name + strlen( prefix );
	for ( p = file; *p; p++ ) {
		if ( *p == '/' || *p == '\\' || *p == ':' || ( p[0] == '.' && p[1] == '.' ) ) {
			return qfalse;
		}
	}
	dot = strrchr( file, '.' );
	if ( !dot ) {
		return qfalse;
	}
	Q_strncpyz( ext, dot + 1, sizeof( ext ) );
	if ( Q_stricmp( ext, va( "dm_%d", com_protocol->integer ) ) && Q_stricmp( ext, "dmi" ) && Q_stricmp( ext, "jpg" ) ) {
		return qfalse;
	}
	Q_strncpyz( base, file, (int)( dot - file ) + 1 < (int)sizeof( base ) ? (int)( dot - file ) + 1 : (int)sizeof( base ) );
	if ( !Q_stricmp( base, "@last" ) ) {
		char	**list;
		char	*names[1024];
		char	demoext[16], self[MAX_OSPATH];
		int		num, n = 0, i;

		Com_sprintf( demoext, sizeof( demoext ), ".dm_%d", com_protocol->integer );
		list = FS_ListFiles( "demos", demoext, qfalse, &num );
		for ( i = 0; i < num && n < 1024; i++ ) {
			Com_sprintf( self, sizeof( self ), "demos/%s", list[i] );
			if ( svf.active && !Q_stricmp( self, svf.path ) ) {
				continue;	// still being written
			}
			names[n++] = list[i];
		}
		if ( !n ) {
			FS_FreeFileList( list );
			return qfalse;
		}
		// auto_ / replay_ / server_ names start with the date after their prefix: newest by the file's own time
		{
			int best = 0;
			long bestT = -1;
			for ( i = 0; i < n; i++ ) {
				char  info[1024], *buf = NULL, b[MAX_QPATH], *d;
				long  t = 0;
				Q_strncpyz( b, names[i], sizeof( b ) );
				d = strrchr( b, '.' );
				if ( d ) {
					*d = 0;
				}
				if ( FS_ReadFileEx( va( "demos/%s.dmi", b ), (void **)&buf, qtrue ) > 0 && buf ) {
					Q_strncpyz( info, buf, sizeof( info ) );
					FS_FreeFile( buf );
					t = atol( Info_ValueForKey( info, "time" ) ) + atol( Info_ValueForKey( info, "length" ) );
				}
				if ( t > bestT ) {
					bestT = t;
					best = i;
				}
			}
			Q_strncpyz( base, names[best], sizeof( base ) );
			if ( strrchr( base, '.' ) ) {
				*strrchr( base, '.' ) = 0;
			}
		}
		FS_FreeFileList( list );
		Com_sprintf( name, size, "%s%s.%s", prefix, base, ext );
	}
	return qtrue;
}

/*
demolist (client command): the server's newest demos, as "frdemo <name> <map> <seconds> <time>" prints
*/
void SVR_DemoList( client_t *cl ) {
	char	**list;
	char	demoext[16];
	int		num, i, sent = 0;
	char	*names[1024];

	if ( !sv_allowDemoDownload->integer ) {
		SV_SendServerCommand( cl, "print \"This server does not share its demos (sv_allowDemoDownload 0).\n\"" );
		return;
	}
	Com_sprintf( demoext, sizeof( demoext ), ".dm_%d", com_protocol->integer );
	list = FS_ListFiles( "demos", demoext, qfalse, &num );
	for ( i = 0; i < num && i < 1024; i++ ) {
		names[i] = list[i];
	}
	qsort( names, num < 1024 ? num : 1024, sizeof( names[0] ), SVR_StrCmpRev );
	for ( i = 0; i < num && i < 1024 && sent < 12; i++ ) {
		char  info[1024], *buf = NULL, b[MAX_QPATH];
		Q_strncpyz( b, names[i], sizeof( b ) );
		if ( strrchr( b, '.' ) ) {
			*strrchr( b, '.' ) = 0;
		}
		info[0] = 0;
		if ( FS_ReadFileEx( va( "demos/%s.dmi", b ), (void **)&buf, qtrue ) > 0 && buf ) {
			Q_strncpyz( info, buf, sizeof( info ) );
			FS_FreeFile( buf );
		}
		SV_SendServerCommand( cl, "print \"%s  %s  %ss\n\"", b, Info_ValueForKey( info, "maps" ), Info_ValueForKey( info, "length" ) );
		sent++;
	}
	FS_FreeFileList( list );
	if ( !sent ) {
		SV_SendServerCommand( cl, "print \"This server has no demos yet.\n\"" );
	}
}

void SVR_InitDownloads( void ) {
	sv_allowDemoDownload = Cvar_Get( "sv_allowDemoDownload", "1", CVAR_ARCHIVE );
}
