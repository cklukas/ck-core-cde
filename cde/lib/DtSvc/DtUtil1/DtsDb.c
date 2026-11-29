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
/*
 * (c) Copyright 1993, 1994 Hewlett-Packard Company                     *
 * (c) Copyright 1993, 1994 International Business Machines Corp.       *
 * (c) Copyright 1993, 1994 Sun Microsystems, Inc.                      *
 * (c) Copyright 1993, 1994 Novell, Inc.                                *
 */
/*
 *+SNOTICE
 *
 *	$TOG: DtsDb.c /main/10 1998/10/23 13:48:04 mgreess $
 *
 *	RESTRICTED CONFIDENTIAL INFORMATION:
 *	
 *	The information in this document is subject to special
 *	restrictions in a confidential disclosure agreement bertween
 *	HP, IBM, Sun, USL, SCO and Univel.  Do not distribute this
 *	document outside HP, IBM, Sun, USL, SCO, or Univel wihtout
 *	Sun's specific written approval.  This documment and all copies
 *	and derivative works thereof must be returned or destroyed at
 *	Sun's request.
 *
 *	Copyright 1993 Sun Microsystems, Inc.  All rights reserved.
 *
 *+ENOTICE
 */
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#ifdef	SUN_DB
#include <sys/mman.h>
#endif
#include <string.h>
#include <Dt/DbReader.h>
#include "Dt/DtsDb.h"
#include <Dt/UserMsg.h>
#include "DtSvcLock.h"

extern int _MMWriteDb(DtDirPaths *dirs, int num_db, DtDtsDbDatabase **db_list,
                      const char *CacheFile);



#define PADMEM 10

static	DtDtsDbDatabase	**db_list;
static	int	num_db = 0;

void
_DtDtsDbPrintFields(DtDtsDbRecord  *rec_ptr, FILE *fd)
{
	int		fld;
	DtDtsDbField	*fld_ptr;

	for(fld = 0; fld < rec_ptr->fieldCount; fld++)
	{
		fld_ptr = rec_ptr->fieldList[fld];
		fprintf(fd, "\t\t[%d]\t%s\t%s\n", fld,
			XrmQuarkToString(fld_ptr->fieldName),
			fld_ptr->fieldValue?
				fld_ptr->fieldValue:"(NULL)");
	}
}

void
_DtDtsDbPrintRecords(DtDtsDbDatabase  *db_ptr, FILE *fd)
{
	int		rec;
	DtDtsDbRecord	*rec_ptr;

	_DtSvcProcessLock();
	fprintf(fd, "%d Records\n", db_ptr->recordCount);
	for(rec = 0; rec < db_ptr->recordCount; rec++)
	{
		rec_ptr = db_ptr->recordList[rec];
		fprintf(fd, "\tRec[%d] name = %s\n\t%d Fields\n", rec,
			XrmQuarkToString(rec_ptr->recordName),
			rec_ptr->fieldCount);
		_DtDtsDbPrintFields(rec_ptr, fd);
	}
	_DtSvcProcessUnlock();
}

void
_DtDtsDbPrint(FILE *org_fd)
{
	int		db;
	int		rec;
	DtDtsDbDatabase	*db_ptr;
	DtDtsDbRecord	*rec_ptr;
	FILE		*fd = org_fd;

	_DtSvcProcessLock();
	for(db = 0; db < num_db; db++)
	{
		if(!db_list[db])
		{
			continue;
		}
		db_ptr = db_list[db];
		if(fd == 0)
		{
			if (chdir("/tmp") != 0)
			{
				/* the dump goes to the current directory */
			}
			if((fd = fopen(db_ptr->databaseName, "w")) == nullptr)
			{
			    _DtSimpleError(
					DtProgName, DtError, nullptr,
					db_ptr->databaseName, nullptr);
			    continue;
			}
		}
		fprintf(fd, "DB[%d] ", db);
		fprintf(fd, "name = %s\n", db_ptr->databaseName);
		_DtDtsDbPrintRecords(db_ptr, fd);
		if(org_fd == 0)
		{
			fclose(fd);
			fd = 0;
		}
	}
	_DtSvcProcessUnlock();
}

int
_DtDtsDbCompareRecordNames(const void *a, const void *b)
{
	DtDtsDbRecord *const *record1 = a;
	DtDtsDbRecord *const *record2 = b;

	return ((*record1)->recordName - (*record2)->recordName);
}

int
_DtDtsDbCompareFieldNames(const void *a, const void *b)
{
	DtDtsDbField *const *field1 = a;
	DtDtsDbField *const *field2 = b;

	return ((*field1)->fieldName - (*field2)->fieldName);
}

#include <Dt/Dts.h>

/*
 * Allocates a database with the given name.  Returns nullptr when memory
 * is exhausted.
 */
static DtDtsDbDatabase *
_DtDtsDbNewDatabase(const char *name)
{
	DtDtsDbDatabase	*db = (DtDtsDbDatabase *)calloc(1, sizeof(DtDtsDbDatabase));
	char		*db_name;

	if (db == nullptr)
	{
		return(nullptr);
	}
	db_name = strdup(name);
	if (db_name == nullptr)
	{
		free(db);
		return(nullptr);
	}
	db->databaseName = db_name;
	db->ActionSequenceNumber = 0;
	return(db);
}

DtDtsDbDatabase **
_DtDtsDbInit(void)
{
	DtDtsDbDatabase	**db;

	_DtSvcProcessLock();
	num_db = 0;
	db = (DtDtsDbDatabase **)calloc(num_db+3, sizeof(DtDtsDbDatabase *));
	if (db == nullptr)
	{
		_DtSvcProcessUnlock();
		return(nullptr);
	}
	db[0] = _DtDtsDbNewDatabase(DtDTS_DC_NAME);
	db[1] = _DtDtsDbNewDatabase(DtDTS_DA_NAME);
	if (db[0] == nullptr || db[1] == nullptr)
	{
		if (db[0])
		{
			free(db[0]->databaseName);
			free(db[0]);
		}
		if (db[1])
		{
			free(db[1]->databaseName);
			free(db[1]);
		}
		free(db);
		_DtSvcProcessUnlock();
		return(nullptr);
	}
	db_list = db;
	num_db = 2;

	_DtSvcProcessUnlock();
	return(db);
}

char **
_DtsDbListDb(void)
{
	int	i;
	char	**list = 0;

	_DtSvcProcessLock();
	for ( i = 0; db_list && db_list[i]; i++ );

	if(i > 0)
	{
		list = (char **)calloc(i+1, sizeof(char *));
		for ( i = 0; list && db_list[i]; i++ )
		{
			list[i] = (char *)strdup(db_list[i]->databaseName);
			if (list[i] == nullptr)
			{
				while (i-- > 0)
				{
					free(list[i]);
				}
				free(list);
				list = nullptr;
			}
		}
	}
	_DtSvcProcessUnlock();
	return(list);
}

DtDtsDbDatabase *
_DtDtsDbAddDatabase( char *db_name )
{
	int i = 0;
	DtDtsDbDatabase	**new_db_list;
	DtDtsDbDatabase *ret_db;

	_DtSvcProcessLock();
	if ( !db_list )
	{
		_DtDtsDbInit();
		if ( !db_list )
		{
		 _DtSvcProcessUnlock();
		 return nullptr;
	}
       }
	for ( i = 0; db_list[i]; i++ )
	{
		if ( !strcmp(db_list[i]->databaseName,db_name) )
		{
			/*
			 * A database with the given name already exists.
			 * return a pointer to the existing database.
			 */
			ret_db = db_list[i];
		        _DtSvcProcessUnlock();

			return ret_db;
		}
	}	
	/*
	 * We now have a count of the existing databases.
	 * allocate enough space for the existing databases + the new one 
	 * + a NULL pointer to terminate the vector.
	 */

	new_db_list = (DtDtsDbDatabase **)calloc(i+2,sizeof(DtDtsDbDatabase *));
	if ( new_db_list == nullptr )
	{
	 _DtSvcProcessUnlock();
	 return nullptr;
	}
	new_db_list[i] = _DtDtsDbNewDatabase(db_name);
	if ( new_db_list[i] == nullptr )
	{
		free(new_db_list);
	 _DtSvcProcessUnlock();
	 return nullptr;
	}
	memmove(new_db_list,db_list,sizeof(DtDtsDbDatabase *) * i );
	free(db_list);
	db_list = new_db_list;
	num_db++;

	ret_db = db_list[i];
	_DtSvcProcessUnlock();

	return ret_db;
}

int
_DtDtsDbDeleteDb(DtDtsDbDatabase *db)
{
	int	i;
	int	flag = 0;

	_DtSvcProcessLock();
	_DtDtsDbDeleteRecords(db);
	free(db->databaseName);
	free(db);

	for(i = 0; db_list[i]; i++)
	{
		if(db_list[i] == db)
		{
			flag = 1;
			db_list[i] = 0;
		}
		if(flag)
		{
			db_list[i] = db_list[i+1];
		}
	}
	if(db_list[0] == 0)
	{
		free(db_list);
		db_list = 0;
	}
	_DtSvcProcessUnlock();
	return(0);
}


DtDtsDbDatabase *
_DtDtsDbGet(char *name)
{
	DtDtsDbDatabase *ret_db;
	int		i;

	_DtSvcProcessLock();
	if(!db_list)
	{
		_DtDtsDbInit();
	}
	for(i = 0; db_list && db_list[i] && db_list[i]->databaseName; i++)
	{
		if(strcmp(db_list[i]->databaseName, name) == 0)
		{
			ret_db = db_list[i];
		        _DtSvcProcessUnlock();

			return(ret_db);
		}
	}
	_DtSvcProcessUnlock();
	return(nullptr);
}

void
_DtDtsDbFieldSort(DtDtsDbRecord *rec, _DtDtsDbFieldCompare compare)
{
	if(compare == nullptr)
	{
		compare = _DtDtsDbCompareFieldNames;
	}
	if(rec->fieldList != nullptr && rec->fieldCount > 1)
	{
		qsort(rec->fieldList,
			rec->fieldCount,
			sizeof(DtDtsDbField *),
			compare);
	}
	rec->compare = compare;
}

void
_DtDtsDbRecordSort(DtDtsDbDatabase *db, _DtDtsDbRecordCompare compare)
{
	if(compare == nullptr)
	{
		compare = _DtDtsDbCompareRecordNames;
	}
	if(db->recordList != nullptr && db->recordCount > 1)
	{
		qsort(db->recordList,
			db->recordCount,
			sizeof(DtDtsDbRecord *),
			compare);
	}
	db->compare = compare;
}

DtDtsDbField *
_DtDtsDbGetField(DtDtsDbRecord *rec, char *name)
{
	int i;

	/*
	 * Field names have been quarked so quark 'name' and
	 * do a linear search for the quark'ed field name.
	 */
	XrmQuark	tmp = XrmStringToQuark (name);

	for (i = 0; i < rec->fieldCount; i++)
	{
		if (rec->fieldList[i]->fieldName == tmp)
		{
			return (rec->fieldList[i]);
		}
	}
	return(nullptr);
}

char *
_DtDtsDbGetFieldByName(DtDtsDbRecord *rec, char *name)
{
	DtDtsDbField	*result;

	result = _DtDtsDbGetField(rec, name);
	if(result)
	{
		return(result->fieldValue);
	}
	else
	{
		return(nullptr);
	}

}

DtDtsDbRecord *
_DtDtsDbGetRecordByName(DtDtsDbDatabase *db, char *name)
{
	DtDtsDbRecord	srch;
	DtDtsDbRecord	**result;
	DtDtsDbRecord	*s = &srch;
	int i;
	XrmQuark 	name_quark = XrmStringToQuark(name);

	/*
	 * If the fields are not sorted in alphanumeric order
	 * by name a binary search will fail.  So do the slow but
	 * sure linear search.
	 */
	if(db->compare != _DtDtsDbCompareRecordNames)
	{

		for (i = 0; i < db->recordCount; i++)
		{
			if (db->recordList[i]->recordName == name_quark)
			{
				return (db->recordList[i]);
			}
		}
		return nullptr;
	}

	srch.recordName = name_quark;	

	if(db->recordCount == 0 || db->recordList == nullptr)
	{
		result = nullptr;
	}
	else
	{
		result = (DtDtsDbRecord **)bsearch(&s,
			db->recordList,
			db->recordCount,
			sizeof(DtDtsDbRecord *),
			_DtDtsDbCompareRecordNames);
	}

	if(result)
	{
		return(*result);
	}
	else
	{
		return(nullptr);
	}

}

DtDtsDbRecord *
_DtDtsDbAddRecord(DtDtsDbDatabase *db)
{
	DtDtsDbRecord	**newlist;
	DtDtsDbRecord	*newrec;
	int		rec = db->recordCount;

	db->compare = (_DtDtsDbRecordCompare)nullptr;
	if(rec%PADMEM == 0)
	{
		newlist = (DtDtsDbRecord **)calloc(rec+PADMEM,
				sizeof(DtDtsDbRecord *));
		if(newlist == nullptr)
		{
			return(nullptr);
		}
		if(db->recordList)
		{
			memmove(newlist, db->recordList,
				rec*sizeof(DtDtsDbRecord *));
			free(db->recordList);
		}
		db->recordList = newlist;
	}
	newrec = (DtDtsDbRecord *)calloc(1, sizeof(DtDtsDbRecord));
	if(newrec == nullptr)
	{
		return(nullptr);
	}
	db->recordList[rec] = newrec;
	db->recordCount++;

	return(newrec);
}

int
_DtDtsDbDeleteRecord(DtDtsDbRecord *rec, DtDtsDbDatabase *db)
{
	int	i;

	_DtDtsDbDeleteFields(rec);
	free(rec);

	for(i = 0; i < db->recordCount; i++)
	{
		if(db->recordList[i] == rec)
		{
			memmove(	&(db->recordList[i]),
				&(db->recordList[i+1]),
				(db->recordCount - i - 1)*
					sizeof(DtDtsDbRecord *));
			db->recordCount--;
			return(1);
		}
	}

	return(0);
}

int
_DtDtsDbDeleteRecords(DtDtsDbDatabase *db)
{
	int	i;

	for(i = 0; i < db->recordCount; i++)
	{
		_DtDtsDbDeleteFields(db->recordList[i]);
		free(db->recordList[i]);
	}
	free(db->recordList);
	db->recordList = 0;
	return(0);
}

DtDtsDbField *
_DtDtsDbAddField(DtDtsDbRecord *rec)
{
	DtDtsDbField	**newlist;
	DtDtsDbField	*newfld;
	int		flds = rec->fieldCount;

	if(flds%PADMEM == 0)
	{
		newlist = (DtDtsDbField **)calloc(flds+PADMEM,
				sizeof(DtDtsDbField *));
		if(newlist == nullptr)
		{
			return(nullptr);
		}
		if(rec->fieldList)
		{
			memmove(newlist, rec->fieldList,
				flds*sizeof(DtDtsDbField *));
			free(rec->fieldList);
		}
		rec->fieldList = newlist;
	}
	newfld = (DtDtsDbField *)calloc(1, sizeof(DtDtsDbField));
	if(newfld == nullptr)
	{
		return(nullptr);
	}
	rec->fieldList[flds] = newfld;
	rec->fieldCount++;

	return(newfld);
}

int
_DtDtsDbDeleteField(DtDtsDbField *fld, DtDtsDbRecord *rec)
{
	int	i;

	free(fld);
	for(i = 0; i < rec->fieldCount; i++)
	{
		if(rec->fieldList[i] == fld)
		{
			memmove(	&(rec->fieldList[i]),
				&(rec->fieldList[i+1]),
				(rec->fieldCount - i - 1)*
					sizeof(DtDtsDbField *));
			rec->fieldCount--;
			return(1);
		}
	}

	return(0);
}

int
_DtDtsDbDeleteFields(DtDtsDbRecord *rec)
{
	int	i;

	for(i = 0; i < rec->fieldCount; i++)
	{
		free(rec->fieldList[i]->fieldValue);
		free(rec->fieldList[i]);
	}
	free(rec->fieldList);
	rec->fieldList = 0;
	return(0);
}

int
_DtDtsMMCreateFile(DtDirPaths *dirs, const char *CacheFile)
{
	return _MMWriteDb(dirs, num_db, db_list, CacheFile);
}
