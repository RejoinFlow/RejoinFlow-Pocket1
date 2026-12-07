# Keep the shared SDK untouched. Every hook must match the pinned FatFs source.
set(cb_fat_hints_source "${CMAKE_CURRENT_LIST_DIR}/fat-dir-hints.inc")

function(cb_fat_hook anchor replacement)
    string(FIND "${cb_fat_source}" "${anchor}" anchor_at)
    if(anchor_at LESS 0)
        message(FATAL_ERROR "ESP-IDF 5.5.4 FatFs directory code changed. Review the local hint hooks.")
    endif()
    string(LENGTH "${anchor}" anchor_len)
    math(EXPR tail_at "${anchor_at} + ${anchor_len}")
    string(SUBSTRING "${cb_fat_source}" ${tail_at} -1 tail)
    string(FIND "${tail}" "${anchor}" extra_anchor)
    if(NOT extra_anchor LESS 0)
        message(FATAL_ERROR "A FatFs directory hint hook matched more than one source location.")
    endif()
    string(REPLACE "${anchor}" "${replacement}" cb_fat_source "${cb_fat_source}")
    set(cb_fat_source "${cb_fat_source}" PARENT_SCOPE)
endfunction()

function(cb_patch_fat_dir_hints source output)
    file(READ "${source}" cb_fat_source)
    file(READ "${cb_fat_hints_source}" hints)
    string(REPLACE "\r\n" "\n" cb_fat_source "${cb_fat_source}")
    set(read_definition "#define DIR_READ_FILE(dp) dir_read(dp, 0)")
    cb_fat_hook("${read_definition}" "${hints}\n\n${read_definition}")
    set(read_success [=[
						dp->blk_ofs = 0xFFFFFFFF;	/* It has no LFN. */
					}
]=])
    set(remember_read [=[
						dp->blk_ofs = 0xFFFFFFFF;	/* It has no LFN. */
					} else if (!vol) {
						cb_fat_remember(dp);
					}
]=])
    cb_fat_hook("${read_success}" "${remember_read}")
    set(follow_start [=[
static FRESULT follow_path (	/* FR_OK(0): successful, !=0: error code */
	FF_DIR* dp,					/* Directory object to return last directory and found object */
	const TCHAR* path			/* Full-path string to find a file or directory */
]=])
    set(hint_start [=[
static FRESULT follow_path_with_hint (
	FF_DIR* dp,
	const TCHAR* path,
	int allow_hint
]=])
    cb_fat_hook("${follow_start}" "${hint_start}")
    set(follow_find [=[
			res = dir_find(dp);				/* Find an object with the segment name */
]=])
    set(hint_find [=[
#if FF_USE_LFN
			int last_hint = allow_hint && (dp->fn[NSFLAG] & NS_LAST);
			if (last_hint && cb_fat_lookup(dp)) {
				res = FR_OK;
			} else {
				res = dir_find(dp);
				if (res == FR_OK && last_hint) cb_fat_remember(dp);
			}
#else
			(void)allow_hint;
			res = dir_find(dp);
#endif
]=])
    cb_fat_hook("${follow_find}" "${hint_find}")
    set(next_definition "static int get_ldnumber (")
    set(stock_follow [=[
static FRESULT follow_path (FF_DIR *dp, const TCHAR *path)
{
	return follow_path_with_hint(dp, path, 0);
}

]=])
    cb_fat_hook("${next_definition}" "${stock_follow}${next_definition}")
    set(open_follow [=[
		res = follow_path(&dj, path);	/* Follow the file path */
#if !FF_FS_READONLY	/* Read/Write configuration */
]=])
    set(open_hint [=[
		res = follow_path_with_hint(&dj, path, mode == FA_READ);
#if !FF_FS_READONLY	/* Read/Write configuration */
]=])
    cb_fat_hook("${open_follow}" "${open_hint}")
    set(mount_id [=[
	fs->id = ++Fsid;		/* Volume mount ID */
]=])
    cb_fat_hook("${mount_id}" "${mount_id}#if FF_USE_LFN\n\tif (fs->pdrv == 0) cb_fat_reset();\n#endif\n")
    set(unmount_id [=[
		cfs->fs_type = 0;		/* Invalidate the filesystem object to be unregistered */
]=])
    cb_fat_hook("${unmount_id}" "#if FF_USE_LFN\n\t\tif (cfs->pdrv == 0) cb_fat_reset();\n#endif\n${unmount_id}")
    get_filename_component(out_dir "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${out_dir}")
    set(verify "${output}.new")
    file(WRITE "${verify}" "${cb_fat_source}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${verify}" "${output}" COMMAND_ERROR_IS_FATAL ANY)
    file(REMOVE "${verify}")
endfunction()
