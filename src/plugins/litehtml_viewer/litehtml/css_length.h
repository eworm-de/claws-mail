#ifndef LH_CSS_LENGTH_H
#define LH_CSS_LENGTH_H

#include "types.h"

namespace litehtml
{
	class css_length
	{
		union
		{
			float	m_value;
			int		m_predef;
		};
		css_units	m_units;
		bool		m_is_predefined;
	public:
		css_length();
		css_length(float val, css_units units = css_units_px);
		css_length&	operator=(float val);

		bool		is_predefined() const;
		void		predef(int val);
		int			predef() const;
		static css_length predef_value(int val = 0);
		void		set_value(float val, css_units units);
		float		val() const;
		css_units	units() const;
		int			calc_percent(int width) const;
		void		fromString(const string& str, const string& predefs = "", int defValue = 0);
		static css_length from_string(const string& str, const string& predefs = "", int defValue = 0);
		string		to_string() const;
	private:
		// a value within -css_length_max..css_length_max, NaN giving 0
		static float	clamp_value(float val);
	};

	using length_vector = std::vector<css_length>;

	// css_length inlines

	inline css_length::css_length()
	{
		m_value			= 0;
		m_predef		= 0;
		m_units			= css_units_none;
		m_is_predefined	= false;
	}

	inline css_length::css_length(float val, css_units units)
	{
		m_value = clamp_value(val);
		m_units = units;
		m_is_predefined = false;
	}

	inline css_length&	css_length::operator=(float val)
	{
		m_value = clamp_value(val);
		m_units = css_units_px;
		m_is_predefined = false;
		return *this;
	}

	inline bool css_length::is_predefined() const
	{ 
		return m_is_predefined;					
	}

	inline void css_length::predef(int val)		
	{ 
		m_predef		= val; 
		m_is_predefined = true;	
	}

	inline int css_length::predef() const
	{ 
		if(m_is_predefined)
		{
			return m_predef; 
		}
		return 0;
	}

	inline void css_length::set_value(float val, css_units units)
	{ 
		m_value			= clamp_value(val); 
		m_is_predefined = false;	
		m_units			= units;
	}

	inline float css_length::clamp_value(float val)
	{
		if(val != val)
		{
			return 0;
		}
		if(val > (float) css_length_max)
		{
			return (float) css_length_max;
		}
		if(val < (float) -css_length_max)
		{
			return (float) -css_length_max;
		}
		return val;
	}

	inline float css_length::val() const
	{
		if(!m_is_predefined)
		{
			return m_value;
		}
		return 0;
	}

	inline css_units css_length::units() const
	{
		return m_units;
	}

	inline int css_length::calc_percent(int width) const
	{
		if(!is_predefined())
		{
			if(units() == css_units_percentage)
			{
				return clamp_to_length((double) width * (double) m_value / 100.0);
			} else
			{
				return clamp_to_int(val());
			}
		}
		return 0;
	}
}

#endif  // LH_CSS_LENGTH_H
