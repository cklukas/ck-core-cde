/*
 * CDE - Common Desktop Environment
 *
 * Copyright (c) 1993-2012, The Open Group. All rights reserved.
 *
 * These libraries and programs are free software; you can
 * redistribute them and/or modify them under the terms of the GNU
 * Lesser General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option)
 * any later version.
 *
 * These libraries and programs are distributed in the hope that
 * they will be useful, but WITHOUT ANY WARRANTY; without even the
 * implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR
 * PURPOSE. See the GNU Lesser General Public License for more
 * details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with these libraries and programs; if not, write
 * to the Free Software Foundation, Inc., 51 Franklin Street, Fifth
 * Floor, Boston, MA 02110-1301 USA
 */
/* $XConsortium: noio.c /main/8 1996/11/21 19:53:13 drk $
 *
 * File:         noio.c 
 * Language:     C
 *
 * (c) Copyright 1989, Hewlett-Packard Company, all rights reserved.
 *
 * (c) Copyright 1993, 1994 Hewlett-Packard Company			*
 * (c) Copyright 1993, 1994 International Business Machines Corp.	*
 * (c) Copyright 1993, 1994 Sun Microsystems, Inc.			*
 * (c) Copyright 1993, 1994 Novell, Inc.				*
 */

#include <bms/sbport.h> /* NOTE: sbport.h must be the first include. */
#include <bms/MemoryMgr.h>
#define X_INCLUDE_PWD_H
#define XOS_USE_XT_LOCKING
#include <X11/Xos_r.h>
#include <limits.h>
#include <stdint.h>

#include <SPC/spcP.h>
#include "DtSvcLock.h"

/* Global variables */

/*
 * The name of the directory used for authentication and
 * for temporary logfiles.
 */
XeString SPCD_Authentication_Dir = nullptr;

/*
 * This array contains the names of the logfiles the SPC daemon
 * creates.  Before the daemon exits, if any logfiles exist, they 
 * will be removed.
 */
char **SPC_logfile_list = nullptr;

/*----------------------------------------------------------------------+*/
void noio_channel_class_init(object_clasp t)
/*----------------------------------------------------------------------+*/
{
  noio_channel_clasp c =(noio_channel_clasp) t;
  
  c->new_obj    = alloc_channel_object;
  
  c->open       = open_noio_channel_object;
  c->close      = close_local_channel_object;
  c->read       = read_noio_channel_object;
  c->write      = write_noio_channel_object;
  c->reset      = reset_noio_channel_object;
  c->pre_fork   = pre_fork_noio_channel_object;
  c->post_fork  = post_fork_noio_channel_object;
  c->exec_proc  = exec_proc_local_channel_object;
  c->signal     = signal_local_channel_object;
  c->wait_for_termination = local_channel_object_wait_for_termination;
  c->attach     = attach_noio_channel_object;
  c->input      = noio_channel_object_input_handler;
  c->remove_logfile = remove_logfile_local_channel_object;

  /* New B.00 methods */

  c->send_eof   = send_eof_noio_channel_object;
  c->set_termio = set_termio_noio_channel_object;
}

static struct noio_channel_class noio_channel_class_struct = {
  .base = (channel_clasp) &channel_class, /* base class pointer */
  .name = "noio_channel",           /* class name */
  .class_init = noio_channel_class_init,  /* class initialize function */
  .object_size = sizeof(SPC_Channel),      /* size */
  .init = 0
  };

noio_channel_clasp noio_channel_class = &noio_channel_class_struct;

/*
 * Forward declarations
 */

static int is_dir_usable (
	char		*dir);
static char * get_tmp_dir (
	void);


/****************************************************************************
 *
 * is_dir_usable - given a directory name, return 1 if:
 *
 *    #1 the directory exists (determined by stat() succeeding)
 *
 *    #2 the directory is readable
 *
 *    #3 the directory is writeable
 *
 * otherwise, return 0.
 *
 * Parameters:
 *
 *    char	*dir	- the directory to check
 *
 * Return Value:
 *
 *    1 if 'dir' is usable and 0 if it is not
 *
 ****************************************************************************/

static int is_dir_usable (
	char		*dir)
{
   struct stat	stat_buffer;

   if ((stat (dir, &stat_buffer)) != 0) 
      return (0);

   if ((S_ISDIR(stat_buffer.st_mode)) && (access (dir, W_OK | R_OK) == 0))
      return (1);

   return (0);
}

/****************************************************************************
 *
 * get_tmp_dir - determine the name of a directory to use
 *    for temporary logfiles.  The first dirctory in the 
 *    following list that passes the usability test in 
 *    'is_dir_usable' will be returned:
 *
 *       ~/.dt/tmp
 *
 *       ~/.dt
 *
 *       ~/
 *
 * Parameters: NONE
 *
 * Return Value:
 *
 *    char *	-  the name of the temporary directory to use
 *                 or NULL if no usable directory is found.
 *
 * Notes:  
 *
 *    o The caller is responsible for free'ing the returned 
 *      string (if it is not NULL)
 *
 ****************************************************************************/

static char * get_tmp_dir (
	void)
{
   char			*dir;
   size_t		size;
   _Xgetpwparams	pwd_buf;
   struct passwd *	pwd_ret;

   if ((pwd_ret = _XGetpwuid(getuid(), pwd_buf)) == nullptr)
      return (nullptr);

   size = strlen (pwd_ret->pw_dir) + strlen (SPCD_ENV_HOME_DIRECTORY) + 8;
   dir = malloc (size);

   if (!dir)
      return (nullptr);

   (void) snprintf (dir, size, "%s/%s/tmp", pwd_ret->pw_dir, SPCD_ENV_HOME_DIRECTORY);
   if (is_dir_usable (dir))
      return (dir);

   (void) snprintf (dir, size, "%s/%s", pwd_ret->pw_dir, SPCD_ENV_HOME_DIRECTORY);
   if (is_dir_usable (dir))
      return (dir);

   (void) snprintf (dir, size, "%s", pwd_ret->pw_dir);
   if (is_dir_usable (dir))
      return (dir);

   free(dir);
   return (nullptr);
}

/*
 * Create the empty logfile "<dir>/SPCXXXXXX" with mkstemp(3) and return its
 * name in malloc'ed storage, or NULL if the name or the file cannot be made.
 * The file exists (mode 0600, owned by the caller) when this returns, so no
 * other user can plant a file or symbolic link at the name before it is
 * opened.  A NULL or empty dir selects $TMPDIR or the system default.
 */
static char * make_logfile (
	const char *dir)
{
   char		path[PATH_MAX];
   char		*name;
   int		len, fd;

   if (dir == nullptr || *dir == '\0') {
      dir = getenv ("TMPDIR");
      if (dir == nullptr || *dir == '\0')
	 dir = P_tmpdir;
   }

   len = snprintf (path, sizeof (path), "%s/SPCXXXXXX", dir);
   if (len < 0 || (size_t) len >= sizeof (path))
      return (nullptr);

   fd = mkstemp (path);
   if (fd == -1)
      return (nullptr);
   (void) close (fd);

   name = strdup (path);
   if (name == nullptr)
      (void) unlink (path);
   return (name);
}

/*
 ***
 *** Method definitions for noio channel objects
 ***
*/

/*
 * This routine handles initialization for noio channels
 */

/*----------------------------------------------------------------------+*/
SPC_Channel_Ptr open_noio_channel_object(SPC_Channel_Ptr channel,
					 int iomode,
					 XeString hostname)
/*----------------------------------------------------------------------+*/
{
  int i=0;
  SPC_Channel_Ptr result;
  XeString temp_dir_name = nullptr;
  char **new_list;
  int create_failed = 0;
  
  call_parent_method(channel, open, (channel, iomode, hostname), result);

  if(result==SPC_ERROR)
    return(SPC_ERROR);

  if(IS_SPCIO_USE_LOGFILE(iomode)) {

    _DtSvcProcessLock();
    /*
     * The logfile is created here.  Its storage is freed in
     * remove_logfile_local_channel_object.
     */
    if (SPCD_Authentication_Dir != nullptr)
      channel->logfile=make_logfile(SPCD_Authentication_Dir);
    else {
      temp_dir_name = get_tmp_dir ();
      channel->logfile=make_logfile(temp_dir_name);
      free(temp_dir_name);
    }
    create_failed = (channel->logfile == nullptr);

    /*
     * Save the name of the logfile so it can removed by the
     * daemon before it exits.
     */
    if (SPC_logfile_list == nullptr)
      /*
       * Create the first block plus the NULL terminator.
       */
      new_list = (char **) malloc (2 * sizeof (char *));
    else {
      /*
       * Need to add this file to the end of the list.
       */
      for (i = 0; SPC_logfile_list[i] != nullptr; i++);
      if ((size_t) i > SIZE_MAX / sizeof (char *) - 2)
	new_list = nullptr;
      else
	new_list = (char **) realloc (SPC_logfile_list,
				      (i+2) * sizeof (char *));
    }
    if (new_list == nullptr) {
      /*
       * The list keeps its old, valid block.  Without an entry in it the
       * logfile name could not be removed by the daemon, so give the name
       * up and report the failure below.
       */
      if (channel->logfile != nullptr)
	(void) unlink (channel->logfile);
      free (channel->logfile);
      channel->logfile = nullptr;
    }
    else {
      SPC_logfile_list = new_list;
      SPC_logfile_list[i] = (char *) nullptr;
      if (channel->logfile != nullptr)
	SPC_logfile_list[i] = strdup (channel->logfile);
      SPC_logfile_list[i+1] = (char *) nullptr;
      if (channel->logfile != nullptr && SPC_logfile_list[i] == nullptr) {
	/*
	 * No copy of the name for the list (still terminated): the daemon
	 * could not remove the file, so give it up as above.
	 */
	(void) unlink (channel->logfile);
	free (channel->logfile);
	channel->logfile = nullptr;
      }
    }
    _DtSvcProcessUnlock();

    if(!channel->logfile) {
      if (create_failed)
	SPC_Error(SPC_Cannot_Open_Log, "SPC logfile");
      else
	SPC_Error(SPC_Out_Of_Memory);
      return(SPC_ERROR);
    }
  }
  
  return(channel);
  
}

/*----------------------------------------------------------------------+*/
int read_noio_channel_object(SPC_Channel_Ptr UNUSED_PARM(channel),
			     int             UNUSED_PARM(connector), /* STDOUT or STDERR */
			     XeString 	     UNUSED_PARM(buffer),
			     int             UNUSED_PARM(nbytes))
/*----------------------------------------------------------------------+*/
  
{
  SPC_Error(SPC_Bad_Operation);
  return(SPC_ERROR);
}

/*----------------------------------------------------------------------+*/
int write_noio_channel_object(SPC_Channel_Ptr UNUSED_PARM(channel),
			      XeString        UNUSED_PARM(buffer),
			      int             UNUSED_PARM(nbytes))
/*----------------------------------------------------------------------+*/
{
  
  SPC_Error(SPC_Bad_Operation);
  return(SPC_ERROR);
}

/*----------------------------------------------------------------------+*/
int pre_fork_noio_channel_object(SPC_Channel_Ptr channel)
/*----------------------------------------------------------------------+*/
{

  int result;
  
  call_parent_method(channel, pre_fork, (channel), result);
  
  if(result==SPC_ERROR)
    return(SPC_ERROR);

  return(TRUE);
}

/*----------------------------------------------------------------------+*/
int post_fork_noio_channel_object(SPC_Channel_Ptr channel,
				  int parentp)
/*----------------------------------------------------------------------+*/
{
  int result, fd;
  
  call_parent_method(channel, post_fork, (channel, parentp), result);

  if(result==SPC_ERROR)
    return(SPC_ERROR);

  
  if (parentp) {		/* Master process */
  }
  else {			/* Slave process */

    /* set up STDIN, STDOUT & STDERR to go to /dev/null,
       or to the appropriate logfile */

    fd=(-1);
    
    spc_dup2(fd, STDIN);

    /* Open logfile if necessary */
    
    if(IS_SPCIO_USE_LOGFILE(channel->IOMode))
      if((fd=open(channel->logfile, O_WRONLY | O_CREAT, 0666)) == ERROR) {
	SPC_Error(SPC_Cannot_Open_Log, channel->logfile);
	return(SPC_ERROR);
      }
    spc_dup2(fd, STDOUT);
    spc_dup2(fd, STDERR);
    
    /* close all other file descriptors */
    
    SPC_Close_Unused();
  }
  return(TRUE);
}

/*----------------------------------------------------------------------+*/
int reset_noio_channel_object(SPC_Channel_Ptr channel)
/*----------------------------------------------------------------------+*/
{
  int result;
  int iomode=channel->IOMode;
  
  call_parent_method(channel, reset, (channel), result);

  if(result==SPC_ERROR)
    return(SPC_ERROR);

  return(TRUE);

}

/*----------------------------------------------------------------------+*/
int attach_noio_channel_object(SPC_Channel_Ptr UNUSED_PARM(channel), 
			       int             UNUSED_PARM(foo))
/*----------------------------------------------------------------------+*/
{
  /* It is an error to try to attach to a noio channel... */
  SPC_Error(SPC_Bad_Operation);
  return(SPC_ERROR);
}

/*----------------------------------------------------------------------+*/
void noio_channel_object_input_handler(void  *UNUSED_PARM(client_data),
				  int        *UNUSED_PARM(source),
				  SPCInputId *UNUSED_PARM(id))
/*----------------------------------------------------------------------+*/
{

  SPC_Error(SPC_Bad_Operation);
  return /* (SPC_ERROR) */;
}

int send_eof_noio_channel_object(SPC_Channel_Ptr UNUSED_PARM(channel))
{
  SPC_Error(SPC_Bad_Operation);
  return(SPC_ERROR);
}

int set_termio_noio_channel_object(SPC_Channel_Ptr UNUSED_PARM(channel),
				   int UNUSED_PARM(connection),
				   int UNUSED_PARM(side),
				   struct termios * UNUSED_PARM(termio))
{
  SPC_Error(SPC_Bad_Operation);
  return(SPC_ERROR);
}
